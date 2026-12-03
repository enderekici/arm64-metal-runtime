#include "process_decoder.hpp"
#include "host_service_registry.hpp"
#include "guest_strings.hpp"
#include "guest_neon.hpp"
#include "guest_vector_crypto.hpp"
#include "process_host.hpp"
#include "process_vector_ops.hpp"
#include "process_sme_lazy.hpp"
#include "process_sme_ops.hpp"
#include "shared_cache.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
namespace arm64metal {
namespace {
using Strings = std::vector<std::string>;
using PCs = std::vector<int64_t>;
using GuestError = std::runtime_error;
template <class T> struct Opt {
  T value{};
  bool present = false;
  Opt() = default;
  Opt(std::nullptr_t) {}
  Opt(T v) : value(v), present(true) {}
  explicit operator bool() const { return present; }
  operator T() const { return value; }
  bool operator==(std::nullptr_t) const { return !present; }
  bool operator!=(std::nullptr_t) const { return present; }
};
template <class T> struct Map : std::map<uint32_t, T> {
  using std::map<uint32_t, T>::map;
  Opt<T> operator[](uint32_t k) const {
    auto p = this->find(k);
    return p == this->end() ? Opt<T>{} : Opt<T>{p->second};
  }
};
inline std::string str(const std::string &s) { return s; }
inline std::string str(bool b) { return b ? "true" : "false"; }
template <class T> std::string str(T n) { return std::to_string(n); }
template <class T> std::string str(Opt<T> n) { return str(n.value); }
template <class T> Opt<T> first(Opt<T> v) { return v; }
template <class T, class... A> Opt<T> first(Opt<T> v, A... a) {
  return v.present ? v : first(a...);
}
inline bool contains(std::initializer_list<uint32_t> vals, uint32_t x) {
  return std::find(vals.begin(), vals.end(), x) != vals.end();
}
inline int ctz(uint64_t v) { return v ? __builtin_ctzll(v) : 64; }
inline Strings operator+(Strings a, const Strings &b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}
inline Instruction make_instruction(Strings code, PCs next) {
  return {std::move(code), std::move(next)};
}
inline void replace_all(std::string &s, const std::string &a,
                        const std::string &b) {
  size_t p = 0;
  while ((p = s.find(a, p)) != std::string::npos) {
    s.replace(p, a.size(), b);
    p += b.size();
  }
}
std::string mappedOffset(const std::string &address, const std::string &count,
                         bool write) {
  return "guest_offset(" + address + ", " + count + ", size, writable, " +
         (write ? "true" : "false") + ", x, resident, config)";
}
} // namespace

Instruction hostCall(const std::string &name,
                     std::optional<int64_t> returnAddress, bool cached,
                     std::optional<int64_t> callerAddress) {
  if (auto lowered = guest_string_call(
          name,
          returnAddress ? std::optional<uint64_t>(*returnAddress)
                        : std::nullopt,
          cached, [](std::string_view a, std::string_view n, bool w) {
            return mappedOffset(std::string(a), std::string(n), w);
          })) {
    return {lowered->code, PCs(lowered->next.begin(), lowered->next.end())};
  }
  const std::map<std::string, int> patternWidths{{"_memset_pattern4", 4},
                                                 {"_memset_pattern8", 8},
                                                 {"_memset_pattern16", 16}};
  bool checkedCopy = name == "___memcpy_chk";
  bool checkedFill = name == "___memset_chk";
  bool copy = name == "_memcpy" || name == "_memmove" || checkedCopy;
  bool zero = name == "_bzero";
  auto pattern = patternWidths.find(name);
  if (copy || zero || name == "_memset" || checkedFill || pattern != patternWidths.end()) {
    std::string count = zero ? "x[1]" : "x[2]";
    std::string destination =
        cached ? mappedOffset("x[0]", count, true) : "x[0]";
    std::string sourceWidth =
        pattern != patternWidths.end() ? str(pattern->second) + "ul" : count;
    std::string source =
        cached ? mappedOffset("x[1]", sourceWidth, false) : "x[1]";
    bool hasSource = copy || pattern != patternWidths.end();
    const bool mappedFill = cached && !hasSource;
    const std::string fillValue = zero ? "0" : "uchar(x[1])";
    std::string sourceBounds =
        !hasSource ? ""
        : cached   ? " || " + source + " == ~0ul"
                   : " || x[1] > size || " + sourceWidth + " > size - x[1]";
    std::string destinationBounds =
        mappedFill ? "!guest_fill_mapped(memory, x[0], " + fillValue + ", " +
                         count + ", size, writable, x, resident, config)"
        : cached ? destination + " == ~0ul"
               : "x[0] > size || " + count +
                     " > size - x[0] || !guest_write(x[0], " + count +
                     ", writable)";
    std::string operation;
    if (pattern != patternWidths.end()) {
      operation = "guest_pattern(memory + " + destination + ", memory + " +
                  source + ", " + count + ", " + str(pattern->second) + ");";
    } else if (copy) {
      const auto helper = name == "_memmove" ? "guest_move" : "guest_copy";
      operation = std::string(helper) + "(memory + " + destination + ", memory + " +
                  source + ", " + count + ");";
    } else if (!mappedFill) {
      operation = "guest_fill(memory + " + destination + ", " +
                  fillValue + ", " + count + ");";
    }
    Strings code{returnAddress ? "x[30] = " + str(*returnAddress) + "ul;" : ""};
    if (checkedCopy || checkedFill) {
      code.push_back("if (x[2] > x[3]) {");
      code.push_back("x[33] = x[30];");
      code.push_back("x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | (uint(c) << 3);");
      const auto failureService = checkedCopy ? kMemcpyChkFailureService
                                              : kMemsetChkFailureService;
      code.push_back("x[35] = " + str(failureService) + "ul; x[34] = 4; return;");
      code.push_back("}");
    }
    const std::string failureAddress = zero
        ? "x[" + str(guestFaultAddress) + "] = x[0]; "
        : "";
    code.insert(code.end(), {"if (" + count + " != 0) {",
         "if (" + destinationBounds + sourceBounds +
             ") { " + failureAddress + "x[33] = pc; x[34] = 2; return; }"});
    if (!operation.empty()) code.push_back(std::move(operation));
    code.insert(code.end(), {"}", "if (x[30] == " + str(guestReturnSentinel) +
             "ul) { x[34] = 0; return; }",
         "if (x[30] >= " + str(guestCodeLimit) + "ul) { x[874] = x[30]; x[33] = pc; x[34] = 3; return; }",
         "pc = x[30]; break;"});
    return {std::move(code), returnAddress ? PCs{*returnAddress} : PCs{}};
  }
  const auto& services = decoder_host_service_ids();
  auto service = services.find(name);
  if (service == services.end())
    throw GuestError("Unsupported executable import " + name);
  return {
      {returnAddress ? "x[30] = " + str(*returnAddress) + "ul;" : "",
       callerAddress && (service->second == 166 || service->second == 167)
           ? "x[874] = " + str(*callerAddress) + "ul;" : "",
       "x[33] = x[30];",
       "x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | (uint(c) << 3);",
       "x[35] = " + str(service->second) + "ul; x[34] = 4; return;"},
      service->second == 3 || service->second == 169 || service->second == 72 || service->second == 150 ||
              !returnAddress
          ? PCs{}
          : PCs{*returnAddress}};
}

Instruction decode_process(uint32_t bits, int64_t pc,
                           const std::map<int64_t, std::string> &imports,
                           const std::map<int64_t, int64_t> &guestStubs,
                           bool cached) {
  auto physical = [&](std::string address, int64_t width,
                      bool load) -> std::string {
    return cached
               ? mappedOffset(address, (std::string(str(width)) + "ul"), !load)
               : address;
  };
  auto outside = [&](std::string address, int64_t width,
                     bool load) -> std::string {
    if (cached) {
      return (std::string(str(physical(address, width, load))) + " == ~0ul");
    }
    return (std::string(str(address)) + " < " + str(16384) + "ul || " +
            str(address) + " > size - " + str(width) + "ul") +
           (load ? (std::string(""))
                 : (std::string(" || !guest_write(") + str(address) + ", " +
                    str(width) + "ul, writable)"));
  };
  auto field = [&](int64_t start, int64_t width) -> uint32_t {
    return (bits >> start) & ((1 << width) - 1);
  };
  auto sign_extend = [&](uint32_t raw, int64_t width) -> int64_t {
    auto sign = 1 << (width - 1);
    return (int64_t(raw) ^ sign) - sign;
  };
  auto reg = [&](uint32_t index, bool sp = false) -> std::string {
    return index == 31 && !sp ? (std::string("0ul"))
                              : (std::string("x[") + str(index) + "]");
  };
  auto next = pc + 4;
  auto rd = field(0, 5), rn = field(5, 5);
  if (auto sme = decode_sme_lazy(bits, pc, cached)) return *sme;
  if (auto sme = lower_sme_instruction(bits, pc, cached)) return *sme;
  const bool legacySIMDDataProcessing =
      (bits & 0x0e000000) == 0x0e000000 && (bits & 0x5e000000) != 0x1e000000;
  const auto streamingIllegal = "if ((x[" + str(guestSMESVCR) +
      "] & 1ul) != 0ul) { x[32] = uint(z) | (uint(n) << 1) | "
      "(uint(v) << 2) | (uint(c) << 3); x[33] = " + str(pc) +
      "ul; x[34] = 14; return; }";
  const auto guardLegacySIMD = [&](Instruction instruction) {
    if (legacySIMDDataProcessing) {
      instruction.code.insert(instruction.code.begin(), streamingIllegal);
    }
    return instruction;
  };
  // SME architectural state. Streaming Z low 128-bit lanes alias the ordinary
  // V register image at x[806..869]; the SME interval stores only the upper
  // six lanes at the fixed M4 SVL.
  if ((bits & 0xffffffe0) == 0xd51b4240) { // MSR SVCR, Xt
    const auto value = reg(rd);
    Strings code{
        "{ ulong smeWantedSVCR = " + value + " & 3ul;",
        "if ((x[" + str(guestSMESVCR) + "] & 1ul) != (smeWantedSVCR & 1ul)) {",
        "x[" + str(guestFPSR) + "] |= 0x0800009ful;",
        "for (uint z = 0u; z < 32u; ++z) {",
        "for (uint lane = 0u; lane < 6u; ++lane) x[" + str(guestSMEZStart) +
            " + z * " + str(guestSMEZStride) + " + lane] = 0ul;",
        "x[806u + z * 2u] = 0ul; x[807u + z * 2u] = 0ul;",
        "}",
        "for (uint p = 0u; p < 16u; ++p) x[" + str(guestSMEPStart) +
            " + p] = 0ul;",
        "}",
        "if ((x[" + str(guestSMESVCR) + "] & 2ul) == 0ul && (smeWantedSVCR & 2ul) != 0ul) {",
        "for (uint word = 0u; word < 512u; ++word) x[" +
            str(guestSMEZAStart) + " + word] = 0ul;",
        "}",
        "x[" + str(guestSMESVCR) + "] = smeWantedSVCR; }"};
    return make_instruction(std::move(code), {next});
  }
  if ((bits & 0xffffffe0) == 0xd53b4240) { // MRS SVCR
    return make_instruction(
        {rd == 31 ? "" : reg(rd) + " = x[" + str(guestSMESVCR) + "] & 3ul;"}, {next});
  }
  if ((bits & 0xffffffe0) == 0xd53bd0a0) { // MRS TPIDR2_EL0
    return make_instruction(
        {rd == 31 ? "" : reg(rd) + " = x[" + str(guestSMETPIDR2) + "];"}, {next});
  }
  if ((bits & 0xffffffe0) == 0xd51bd0a0) { // MSR TPIDR2_EL0
    return make_instruction({"x[" + str(guestSMETPIDR2) + "] = " + reg(rd) + ";"}, {next});
  }
  const auto setStreaming = [&](bool enable) {
    Strings code;
    if (enable) {
      code.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) == 0ul) {");
      code.push_back("x[" + str(guestSMESVCR) + "] |= 1ul;");
      code.push_back("x[" + str(guestFPSR) + "] |= 0x0800009ful;");
    } else {
      code.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) {");
      code.push_back("x[" + str(guestSMESVCR) + "] &= ~1ul;");
      code.push_back("x[" + str(guestFPSR) + "] |= 0x0800009ful;");
    }
    code.push_back("for (uint z = 0u; z < 32u; ++z) {");
    code.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
                   str(guestSMEZStart) + " + z * " + str(guestSMEZStride) +
                   " + lane] = 0ul;");
    code.push_back("x[806u + z * 2u] = 0ul; x[807u + z * 2u] = 0ul;");
    code.push_back("}");
    code.push_back("for (uint p = 0u; p < 16u; ++p) x[" +
                   str(guestSMEPStart) + " + p] = 0ul;");
    code.push_back("}");
    return make_instruction(std::move(code), {next});
  };
  const auto setZA = [&](bool enable) {
    Strings code;
    if (enable) {
      code.push_back("if ((x[" + str(guestSMESVCR) + "] & 2ul) == 0ul) {");
      code.push_back("x[" + str(guestSMESVCR) + "] |= 2ul;");
      code.push_back("for (uint word = 0u; word < 512u; ++word) x[" +
                     str(guestSMEZAStart) + " + word] = 0ul;");
    } else {
      code.push_back("x[" + str(guestSMESVCR) + "] &= ~2ul;");
    }
    if (enable) code.push_back("}");
    return make_instruction(std::move(code), {next});
  };
  switch (bits) {
  case 0xd503437f: return setStreaming(true);  // SMSTART SM
  case 0xd503427f: return setStreaming(false); // SMSTOP SM
  case 0xd503457f: return setZA(true);         // SMSTART ZA
  case 0xd503447f: return setZA(false);        // SMSTOP ZA
  case 0xd503477f: {                           // SMSTART
    auto sm = setStreaming(true);
    auto za = setZA(true);
    sm.code.insert(sm.code.end(), za.code.begin(), za.code.end());
    return sm;
  }
  case 0xd503467f: {                           // SMSTOP
    auto sm = setStreaming(false);
    auto za = setZA(false);
    sm.code.insert(sm.code.end(), za.code.begin(), za.code.end());
    return sm;
  }
  default: break;
  }
  if (const auto operation =
          translate_core::decode_authenticated_return_operation(bits)) {
    const auto step = static_cast<translate_core::AuthenticatedReturnStep>(
        operation->destination);
    const auto successors =
        step == translate_core::AuthenticatedReturnStep::Return
            ? PCs{}
            : PCs{next};
    return translate_core::make_operation_instruction(
        *operation, successors, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc));
  }
  // SIMD&FP data processing (bits 27:25 = 111) with bit 31 set is only the
  // 64-bit FP<->integer conversions (0x9e) and the 0xce/0xcf crypto groups.
  // The AdvSIMD lowerers below match on bits 28:24 alone, so keep every other
  // such word away from them instead of mis-lowering it as a vector op.
  if ((bits & 0x8e000000) == 0x8e000000 && (bits >> 24) != 0x9e) {
    if (auto lowered = lower_vector_crypto(bits, pc)) return guardLegacySIMD(*lowered);
    std::ostringstream message;
    message << "Unsupported ARM64 instruction 0x" << std::hex << std::setw(8)
            << std::setfill('0') << bits << " at __text+0x" << pc;
    throw GuestError(message.str());
  }
  auto decodedOperation = translate_core::decode_operation(bits);
  if (!decodedOperation) {
    decodedOperation = translate_core::decode_vector_memory_operation(bits);
  }
  const bool typedBranch = decodedOperation &&
                           decodedOperation->opcode == translate_core::Opcode::Branch;
  const bool typedBranchLink = decodedOperation &&
                               decodedOperation->opcode == translate_core::Opcode::BranchLink;
  const bool typedBranchRegister = decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::BranchRegister;
  const bool typedBranchZero = decodedOperation &&
                               decodedOperation->opcode == translate_core::Opcode::BranchZero;
  const bool typedBranchCondition = decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::BranchCondition;
  const bool typedTestBitBranch = decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::TestBitBranch;
  if (typedBranch) {
    const auto target = pc + static_cast<std::int32_t>(decodedOperation->immediate);
    if (!imports.count(target) && !guestStubs.count(target)) {
      return translate_core::make_operation_instruction(
          *decodedOperation, {target}, translate_core::LoweringMode::Process,
          guestCodeLimit, static_cast<std::uint64_t>(pc));
    }
  }
  if (typedBranchLink) {
    const auto target = pc + static_cast<std::int32_t>(decodedOperation->immediate);
    if (target >= 0 && static_cast<std::uint64_t>(target) < guestCodeLimit &&
        !imports.count(target) && !guestStubs.count(target)) {
      return translate_core::make_operation_instruction(
          *decodedOperation, {target, next}, translate_core::LoweringMode::Process,
          guestCodeLimit, static_cast<std::uint64_t>(pc));
    }
  }
  if (typedBranchRegister) {
    return translate_core::make_operation_instruction(
        *decodedOperation, {}, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc));
  }
  if (typedBranchZero) {
    const auto target = pc + static_cast<std::int32_t>(decodedOperation->shift);
    return translate_core::make_operation_instruction(
        *decodedOperation, {target, next}, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc));
  }
  if (typedBranchCondition) {
    const auto target = pc + static_cast<std::int32_t>(decodedOperation->immediate);
    return translate_core::make_operation_instruction(
        *decodedOperation, {target, next}, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc));
  }
  if (typedTestBitBranch) {
    const auto target = pc + static_cast<std::int32_t>(decodedOperation->shift);
    return translate_core::make_operation_instruction(
        *decodedOperation, {target, next}, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc));
  }
  if (decodedOperation && !typedBranch && !typedBranchLink &&
      !typedBranchRegister && !typedBranchZero &&
      !typedBranchCondition &&
      !typedTestBitBranch &&
      decodedOperation->opcode != translate_core::Opcode::LoadUnsignedImmediate &&
      decodedOperation->opcode != translate_core::Opcode::StoreUnsignedImmediate &&
      decodedOperation->opcode != translate_core::Opcode::LoadPair &&
      decodedOperation->opcode != translate_core::Opcode::StorePair &&
      decodedOperation->opcode != translate_core::Opcode::LoadUnscaledWriteback &&
      decodedOperation->opcode != translate_core::Opcode::StoreUnscaledWriteback &&
      decodedOperation->opcode != translate_core::Opcode::LoadSignedScalar &&
      decodedOperation->opcode != translate_core::Opcode::LoadLiteral &&
      decodedOperation->opcode != translate_core::Opcode::LoadUnsignedMinMax &&
      decodedOperation->opcode != translate_core::Opcode::LoadVectorMemory &&
      decodedOperation->opcode != translate_core::Opcode::StoreVectorMemory) {
    const auto successors =
        decodedOperation->opcode == translate_core::Opcode::Return
            ? PCs{}
            : PCs{next};
    return guardLegacySIMD(translate_core::make_operation_instruction(
        *decodedOperation, successors, translate_core::LoweringMode::Process,
        guestCodeLimit, static_cast<std::uint64_t>(pc)));
  }
  auto emit = [&](auto... lines) -> Instruction {
    std::vector<std::string> code{lines...};
    if (legacySIMDDataProcessing) code.insert(code.begin(), streamingIllegal);
    for (auto &line : code)
      replace_all(line, "x[34] = 2;", "x[33] = " + str(pc) + "ul; x[34] = 2;");
    Instruction instruction{code, {next}};
    if (decodedOperation &&
        (decodedOperation->opcode == translate_core::Opcode::LoadUnsignedImmediate ||
         decodedOperation->opcode == translate_core::Opcode::StoreUnsignedImmediate ||
         decodedOperation->opcode == translate_core::Opcode::LoadPair ||
         decodedOperation->opcode == translate_core::Opcode::StorePair ||
         decodedOperation->opcode == translate_core::Opcode::LoadUnscaledWriteback ||
         decodedOperation->opcode == translate_core::Opcode::StoreUnscaledWriteback ||
         decodedOperation->opcode == translate_core::Opcode::LoadSignedScalar ||
         decodedOperation->opcode == translate_core::Opcode::LoadLiteral ||
         decodedOperation->opcode == translate_core::Opcode::LoadVectorMemory ||
         decodedOperation->opcode == translate_core::Opcode::StoreVectorMemory)) {
      instruction.operation = *decodedOperation;
    }
    return instruction;
  };
  if (bits == 0xd503201f || (bits & 0xffffff3f) == 0xd503241f) {
    return emit();
  }
  if (bits == 0xd4001001) {
    return make_instruction(
        Strings{
            (std::string("x[33] = ") + str(next) + "ul;"),
            (std::string("x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | "
                         "(uint(c) << 3);")),
            (std::string("x[34] = 13; return;")),
        },
        PCs{});
  }
  auto dataBarrier = bits & 0xfffff0ff;
  if (bits == 0xd5033fdf ||
      (contains({0xd503309f, 0xd50330bf}, dataBarrier) && field(8, 2) != 0)) {
    return emit((std::string("threadgroup_barrier(mem_flags::mem_device);")));
  }
  const auto cacheZeroInstruction = bits & 0xffffffe0U;
  if (cacheZeroInstruction == 0xd53b00e0U || cacheZeroInstruction == 0xd50b7420U) {
    static const auto dczid = [] {
      std::uint64_t value = 16U;
#if defined(__aarch64__)
      __asm__ volatile("mrs %0, dczid_el0" : "=r"(value));
#endif
      return value;
    }();
    if (cacheZeroInstruction == 0xd53b00e0U) {
      return rd == 31 ? emit() : emit(reg(rd) + " = " + str(dczid) + "ul;");
    }
    if ((dczid & 16U) != 0) {
      return make_instruction(
          {"x[33] = " + str(pc) + "ul; x[34] = 14; return;"}, {});
    }
    const auto bytes = 4U << (dczid & 15U);
    const auto size = str(bytes) + "ul";
    return emit("{ ulong address = " + reg(rd) + " & ~" + str(bytes - 1) + "ul;",
                "if (" + outside("address", bytes, false) + ") {",
                // A fully resident block can fail translation because it is
                // protected. Deliver the fault instead of requesting its page.
                "ulong untagged = address & 0x00fffffffffffffful;",
                "for (ulong i = 0; i < resident[0]; ++i) { "
                "device const ulong *range = resident + 1 + 4 * i; "
                "if (untagged >= range[0] && untagged < range[1] && " +
                    size + " <= range[1] - untagged) { x[" +
                    str(guestCacheFaultAddress) + "] = ~0ul; break; } }",
                "x[" + str(guestFaultAddress) + "] = " + reg(rd) +
                    " & 0x00fffffffffffffful; x[34] = 2; return; }",
                "guest_fill(memory + " + physical("address", bytes, false) +
                    ", 0, " + size + "); }");
  }
  if ((bits & 0xffffffe0) == 0xd53bd060) {
    return rd == 31 ? emit()
                    : emit((std::string(str(reg(rd))) + " = x[" +
                            str(guestThreadPointer) + "];"));
  }
  if ((bits & 0xffffffe0) == 0xd53bd040) {
    // Darwin puts the CPU and cluster indices here. The guest has one of each.
    return rd == 31 ? emit() : emit((std::string(str(reg(rd))) + " = 0ul;"));
  }
  // The per-thread JIT write-enable register: only bit 21 is writable, the
  // rest reads as the constant observed on native Darwin.
  if ((bits & 0xffffffe0) == 0xd53ef1a0) {
    return rd == 31 ? emit()
                    : emit((std::string(str(reg(rd))) + " = 0x2010002030100000ul | x[" +
                            str(guestJitWriteState) + "];"));
  }
  if ((bits & 0xffffffe0) == 0xd51ef1a0) {
    const auto wanted = std::string("(") + str(reg(rd)) + " & 0x200000ul)";
    return make_instruction(
        Strings{"if (" + wanted + " != x[" + str(guestJitWriteState) + "]) {",
                "x[" + str(guestJitWriteState) + "] = " + wanted + ";",
                "x[33] = " + str(next) + "ul;",
                "x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | (uint(c) << 3);",
                "x[35] = " + str(kJitWriteStateService) + "ul; x[34] = 4; return;",
                "}"},
        PCs{next});
  }
  // Darwin on this hardware has no MTE and no TINDEX register: every access
  // raises SIGILL, so the guest sees the same fault.
  const auto mteRegister = [&](uint32_t base) {
    return (bits & 0xffffffe0) == base;
  };
  const auto tagCacheOperation =
      (bits & 0xfffff000) == 0xd50b7000 &&
      contains({0x43u, 0x44u, 0xa3u, 0xa5u, 0xc3u, 0xc5u, 0xd3u, 0xd5u, 0xe3u, 0xe5u},
               ((bits >> 4) & 0xf0u) | ((bits >> 5) & 7u));
  if (tagCacheOperation || mteRegister(0xd53b4060) || mteRegister(0xd51b4060) ||
      mteRegister(0xd53b42e0) || mteRegister(0xd51b42e0) ||
      (bits & 0xfffffeff) == 0xd503409f ||
      (bits & 0xff200000) == 0xd9200000 ||
      contains({0x68800000u, 0x69000000u, 0x69800000u}, bits & 0xffc00000) ||
      (bits & 0xffc00000) == 0x91800000 || (bits & 0xffc00000) == 0xd1800000 ||
      (bits & 0xffe0fc00) == 0x9ac01000 || (bits & 0xffe0fc00) == 0x9ac01400 ||
      (bits & 0xffe0fc00) == 0x9ac00000 || (bits & 0xffe0fc00) == 0xbac00000) {
    return make_instruction(
        Strings{std::string("x[33] = ") + str(pc) + "ul; x[34] = 14; return;"},
        PCs{});
  }
  auto conditions = Map<std::string>{{0, (std::string("z"))},
                                     {1, (std::string("!z"))},
                                     {2, (std::string("c"))},
                                     {3, (std::string("!c"))},
                                     {4, (std::string("n"))},
                                     {5, (std::string("!n"))},
                                     {6, (std::string("v"))},
                                     {7, (std::string("!v"))},
                                     {8, (std::string("c && !z"))},
                                     {9, (std::string("!c || z"))},
                                     {10, (std::string("n == v"))},
                                     {11, (std::string("n != v"))},
                                     {12, (std::string("!z && n == v"))},
                                     {13, (std::string("z || n != v"))}};
  auto arithmeticFlags = [&](std::string lhs, std::string rhs, std::string type,
                             bool subtract) -> Strings {
    auto sign = type == (std::string("ulong"))
                    ? (std::string("0x8000000000000000ul"))
                    : (std::string("0x80000000u"));
    auto op = subtract ? (std::string("-")) : (std::string("+"));
    auto result = (std::string(str(type)) + "(" + str(lhs) + " " + str(op) +
                   " " + str(rhs) + ")");
    auto carry = subtract ? (std::string(str(lhs)) + " >= " + str(rhs))
                          : (std::string(str(result)) + " < " + str(lhs));
    auto overflow =
        subtract ? (std::string("(") + str(lhs) + " ^ " + str(rhs) + ")")
                 : (std::string("~(") + str(lhs) + " ^ " + str(rhs) + ")");
    return Strings{(std::string("z = (") + str(result) + " == 0); n = ((" +
                    str(result) + " & " + str(sign) + ") != 0); c = (" +
                    str(carry) + ");"),
                   (std::string("v = ((") + str(overflow) + " & (" + str(lhs) +
                    " ^ " + str(result) + ")) & " + str(sign) + ") != 0;")};
  };
  if (bits == 0xdac1a7fe || bits == 0xd503237f) {
    // Model authenticated returns with a private shadow stack of LR, SP, and
    // signer PC.
    return emit(
        (std::string("if (x[37] >= 256ul) { x[34] = 6; return; }")),
        (std::string("{ ulong slot = 38ul + 3ul * x[37]++;")),
        (std::string("x[slot] = x[30]; x[slot + 1] = x[31]; x[slot + 2] = ") +
         str(pc) + "ul; }"));
  }
  auto checkReturn = [&](std::optional<int64_t> signer) -> Strings {
    auto check = signer ? " || x[slot + 2] != ulong(" + str(*signer) + ")" : "";
    return Strings{
        (std::string("if (x[37] == 0) { x[34] = 6; return; }")),
        (std::string("{ ulong slot = 38ul + 3ul * --x[37];")),
        (std::string("if (x[30] != x[slot] || x[31] != x[slot + 1]") +
         str(check) + ") { x[34] = 6; return; } }"),
    };
  };
  if (bits == 0xd50323ff || (bits & 0xffe0001f) == 0xf3a0001f) {
    std::optional<int64_t> signer =
        bits == 0xd50323ff
            ? std::nullopt
            : std::optional<int64_t>(pc - int64_t(field(5, 16)) * 4);
    return make_instruction(checkReturn(signer), PCs{next});
  }
  auto authenticated = (bits & 0xffe0001f) == 0x5520001f || bits == 0xd65f0fff;
  if (authenticated) {
    std::optional<int64_t> signer =
        bits == 0xd65f0fff
            ? std::nullopt
            : std::optional<int64_t>(pc - int64_t(field(5, 16)) * 4);
    auto authentication = authenticated ? checkReturn(signer) : Strings{};
    return make_instruction(
        authentication +
            Strings{
                (std::string("if (x[30] == ") + str(guestReturnSentinel) +
                 "ul) { x[34] = 0; return; }"),
                (std::string("if (x[30] >= ") + str(guestCodeLimit) +
                 "ul) { x[874] = x[30]; x[33] = pc; x[34] = 3; return; }"),
                (std::string("x[33] = x[30];")),
                (std::string("x[32] = uint(z) | (uint(n) << 1) | (uint(v) << "
                             "2) | (uint(c) << 3);")),
                (std::string("x[34] = 7; return;")),
            },
        PCs{});
  }
  auto immediateBranch = bits & 0xfc000000;
  if (immediateBranch == 0x94000000 || typedBranch) {
    auto linked = immediateBranch == 0x94000000;
    auto target = pc + (typedBranch
                            ? static_cast<std::int32_t>(decodedOperation->immediate)
                            : sign_extend(field(0, 26), 26) * 4);
    auto usesGuestAllocator =
        (imports.count(target) &&
         imports.at(target) == (std::string("_malloc_size"))) &&
        (target >= SharedCache::guestBase && target < SharedCache::guestLimit);
    if (imports.count(target) && !usesGuestAllocator) {
      auto name = imports.at(target);
      return hostCall(
          name, linked ? std::optional<int64_t>(next) : std::nullopt, cached, pc);
    }
    auto destination =
        (guestStubs.count(target) ? guestStubs.at(target) : target);
    return make_instruction(
        Strings{
            linked ? (std::string("for (ulong auth_index = x[37]; auth_index > 0ul; --auth_index) { ") +
                      "ulong auth_slot = 38ul + 3ul * (auth_index - 1ul); " +
                      "if (x[auth_slot + 2] >= 0xffffffff00000000ul) { --x[auth_slot + 2]; break; } }")
                   : (std::string("")),
            linked ? (std::string("x[30] = ") + str(next) + "ul;")
                   : (std::string("")),
            (std::string("pc = ") + str(destination) + "ul; break;"),
        },
        linked ? PCs{destination, next} : PCs{destination});
  }
  if ((bits & 0xffe0fc00) == 0x9ac03000) {
    return rd == 31 ? emit()
                    : emit((std::string(str(reg(rd))) + " = guest_pacga(x, " +
                            str(reg(rn)) + ", " + str(reg(field(16, 5), true)) +
                            ");"));
  }
  const bool stripLinkRegister = bits == 0xd50320ff;  // XPACLRI
  if (stripLinkRegister || (bits & 0xfffffbe0) == 0xdac143e0) {
    const auto destination = stripLinkRegister ? 30 : rd;
    return destination == 31 ? emit()
        : emit("x[" + str(destination) + "] = strip_guest_pointer(x, x[" +
               str(destination) + "]);");
  }
  const bool authIP = (bits & 0xffffff3f) == 0xd503211f;
  // The key-B SP hints use the authenticated-return shadow stack above.
  const bool authLinkRegister = contains(
      {0xd503231f, 0xd503233f, 0xd503235f, 0xd503239f, 0xd50323bf, 0xd50323df}, bits);
  const bool authZeroModifier = (bits & 0xffffe3e0) == 0xdac123e0;
  if (authIP || authLinkRegister ||
      ((authZeroModifier || (bits & 0xffffe000) == 0xdac10000) && rd != 31)) {
    const auto destination = authIP ? 17 : authLinkRegister ? 30 : rd;
    const auto authenticate = field(authIP || authLinkRegister ? 7 : 12, 1) == 1;
    const std::string operation = authenticate ? "authenticate_guest_pointer"
                                               : "sign_guest_pointer";
    const auto key = authIP || authLinkRegister ? field(6, 1) : field(10, 2);
    const auto failure = authenticate ? (key >= 2 ? 9 : 12) : guestTokenTableFullStatus;
    const std::string result = authenticate ? "~0ul" : "0ul";
    const auto modifier = authIP ? "x[16]"
        : authLinkRegister ? (field(5, 1) == 1 ? "x[31]" : "0ul")
        : authZeroModifier ? "0ul" : reg(rn, true);
    // Darwin disables the link-register signing hints in a plain ARM64 process.
    const std::string scope = authLinkRegister ? "if (!@GUEST_PLAIN_ARM64_MAIN@) {" : "{";
    return emit(
        (scope + " ulong result = " + str(operation) + "(x, x[" +
         str(destination) + "], " + str(modifier) + ", " + str(key) + "ul);"),
        (std::string("if (result == ") + str(result) + ") { x[" +
         str(guestFaultAddress) + "] = x[" + str(destination) + "]; x[" +
         str(guestCacheFaultAddress) + "] = " + str(modifier) + "; x[33] = " +
         str(pc) + "ul; x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | (uint(c) << 3); " +
         "x[34] = " + str(failure) + "; return; }"),
        (std::string("x[") + str(destination) + "] = result; }"));
  }
  auto authZero = bits & 0xfffff81f;
  auto authRegister = bits & 0xfffff800;
  if (contains({0xd61f081f, 0xd63f081f}, authZero) ||
      contains({0xd71f0800, 0xd73f0800}, authRegister)) {
    auto zero = contains({0xd61f081f, 0xd63f081f}, authZero);
    auto linked = field(21, 1) == 1;
    auto modifier = zero ? (std::string("0ul")) : reg(rd, true);
    auto key = field(10, 1);
    return make_instruction(
        Strings{
            (std::string("{ ulong target = authenticate_guest_pointer(x, ") +
             str(reg(rn)) + ", " + str(modifier) + ", " + str(key) + "ul);"),
            (std::string("if (target >= ") + str(guestCodeLimit) + "ul) { x[" +
             str(guestFaultAddress) + "] = " + str(reg(rn)) + "; x[" +
             str(guestCacheFaultAddress) + "] = " + str(modifier) +
             "; x[33] = " + str(pc) + "ul; x[34] = 10; return; }"),
            linked ? (std::string("x[30] = ") + str(next) + "ul;")
                   : (std::string("")),
            (std::string("pc = target; } break;")),
        },
        linked ? PCs{next} : PCs{});
  }
  if ((bits & 0x7ffffc00) == 0x5ac00000) {
    auto source = reg(rn);
    auto low = (std::string("reverse_bits(uint(") + str(source) + "))");
    auto result = field(31, 1) == 0 ? low
                                    : (std::string("(ulong(") + str(low) +
                                       ") << 32) | ulong(reverse_bits(uint(" +
                                       str(source) + " >> 32)))");
    return rd == 31
               ? emit()
               : emit((std::string(str(reg(rd))) + " = " + str(result) + ";"));
  }
  if ((bits & 0xffe00c00) == 0xf8a00800 || (bits & 0xffe00c00) == 0xf8800000 ||
      (bits & 0xffc00000) == 0xf9800000 || (bits & 0xff000000) == 0xd8000000) {
    return emit();
  }
  auto leadingCount = bits & 0x7ffff800;
  if (leadingCount == 0x5ac01000) {
    auto wide = field(31, 1) != 0;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto width = wide ? 64 : 32;
    auto signCount = field(10, 1) != 0;
    auto normalize = signCount ? (std::string("value ^= ") + str(type) +
                                  "(0) - (value >> " + str(width - 1) + ");")
                               : (std::string(""));
    return emit(rd == 31
                    ? (std::string(""))
                    : (std::string("{ ") + str(type) + " value = " + str(type) +
                       "(" + str(reg(rn)) + "); " + str(normalize) + " " +
                       str(reg(rd)) + " = (value == 0 ? " + str(width) +
                       "u : clz(value)) - " + str(signCount ? 1 : 0) + "u; }"));
  }
  auto select = bits & 0x7fe00c00;
  if (contains({0x1a800000, 0x1a800400, 0x5a800000, 0x5a800400}, select) &&
      (bool(conditions[field(12, 4)]))) {
    auto condition = conditions[field(12, 4)];
    auto type =
        field(31, 1) == 0 ? (std::string("uint")) : (std::string("ulong"));
    auto right = reg(field(16, 5));
    std::string alternative;
    switch (select) {
    case 0x1a800400:
      alternative = (std::string(str(right)) + " + 1ul");
      break;
    case 0x5a800000:
      alternative = (std::string("~") + str(right));
      break;
    case 0x5a800400:
      alternative = (std::string("0ul - ") + str(right));
      break;
    default:
      alternative = right;
      break;
    }
    return emit(rd == 31 ? (std::string(""))
                         : (std::string(str(reg(rd))) + " = " + str(type) +
                            "((" + str(condition) + ") ? " + str(reg(rn)) +
                            " : " + str(alternative) + ");"));
  }
  if ((bits & 0xff000010) == 0x54000000) {
    if (auto condition = conditions[field(0, 4)]; condition) {
      auto target = pc + sign_extend(field(5, 19), 19) * 4;
      return make_instruction(
          Strings{(std::string("pc = (") + str(condition) + ") ? " +
                   str(target) + "ul : " + str(next) + "ul; break;")},
          PCs{target, next});
    }
  }
  auto flagsImmediate = (bits & 0x3f800000) == 0x31000000;
  auto flagsShifted = (bits & 0x3f200000) == 0x2b000000;
  auto flagsExtended = (bits & 0x3fe00000) == 0x2b200000;
  if (flagsImmediate || flagsShifted || flagsExtended) {
    auto subtract = field(30, 1) == 1;
    auto wide = field(31, 1) == 1;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto lhs = (std::string(str(type)) + "(" +
                str(reg(rn, flagsImmediate || flagsExtended)) + ")");
    std::string rhs;
    if (flagsImmediate) {
      rhs = (std::string(str(type)) + "(" +
             str(field(10, 12) << (field(22, 1) * 12)) + "u)");
    } else {
      auto source = reg(field(16, 5));
      if (flagsExtended) {
        auto distance = field(10, 3);
        if (!(distance <= 4)) {
          throw GuestError((std::string("Invalid extended arithmetic shift")));
        }
        auto conversion = Strings{(std::string("uchar")),
                                  (std::string("ushort")),
                                  (std::string("uint")),
                                  (std::string("ulong")),
                                  (std::string("char")),
                                  (std::string("short")),
                                  (std::string("int")),
                                  (std::string("long"))}[int64_t(field(13, 3))];
        rhs = (std::string("(") + str(type) + "(" + str(conversion) + "(" +
               str(source) + ")) << " + str(distance) + ")");
      } else {
        auto distance = field(10, 6);
        auto shift = field(22, 2);
        if (!(distance < (wide ? 64 : 32) && shift < 3)) {
          throw GuestError((std::string("Invalid arithmetic shift")));
        }
        if (shift == 2) {
          rhs = (std::string(str(type)) + "(" +
                 str(wide ? (std::string("long")) : (std::string("int"))) +
                 "(" + str(source) + ") >> " + str(distance) + ")");
        } else {
          rhs = (std::string("(") + str(type) + "(" + str(source) + ") " +
                 str(shift == 0 ? (std::string("<<")) : (std::string(">>"))) +
                 " " + str(distance) + ")");
        }
      }
    }
    auto op = subtract ? (std::string("-")) : (std::string("+"));
    auto assign = rd == 31
                      ? (std::string(""))
                      : (std::string(str(reg(rd))) + " = " + str(type) + "(" +
                         str(lhs) + " " + str(op) + " " + str(rhs) + ");");
    return make_instruction(
        arithmeticFlags(lhs, rhs, type, subtract) + Strings{assign}, PCs{next});
  }
  if ((bits & 0x3fe00410) == 0x3a400000 && (bool(conditions[field(12, 4)]))) {
    auto condition = conditions[field(12, 4)];
    auto type =
        field(31, 1) == 1 ? (std::string("ulong")) : (std::string("uint"));
    auto flags = field(0, 4);
    auto lhs = (std::string(str(type)) + "(" + str(reg(rn)) + ")");
    auto rhs =
        field(11, 1) == 1
            ? (std::string(str(type)) + "(" + str(field(16, 5)) + "u)")
            : (std::string(str(type)) + "(" + str(reg(field(16, 5))) + ")");
    return make_instruction(
        Strings{(std::string("if (") + str(condition) + ") {")} +
            arithmeticFlags(lhs, rhs, type, field(30, 1) == 1) +
            Strings{(std::string("} else { n = ") + str(flags & 8) +
                     "; z = " + str(flags & 4) + "; c = " + str(flags & 2) +
                     "; v = " + str(flags & 1) + "; }")},
        PCs{next});
  }
  if ((bits & 0x7f800000) == 0x11000000 || (bits & 0x7f800000) == 0x51000000) {
    auto immediate = field(10, 12) << (field(22, 1) * 12);
    auto operation =
        field(30, 1) == 0 ? (std::string("+")) : (std::string("-"));
    auto type =
        field(31, 1) == 0 ? (std::string("uint")) : (std::string("ulong"));
    return emit((std::string(str(reg(rd, true))) + " = " + str(type) + "(" +
                 str(reg(rn, true)) + " " + str(operation) + " " +
                 str(immediate) + "ul);"));
  }
  if (((bits & 0x7fa00000) == 0x13800000) && (field(22, 1) == field(31, 1)) &&
      (rd != 31)) {
    auto width = field(31, 1) == 1 ? 64 : 32;
    auto type = width == 64 ? (std::string("ulong")) : (std::string("uint"));
    auto shift = int64_t(field(10, 6));
    if (!(shift < width)) {
      throw GuestError((std::string("Invalid EXTR shift")));
    }
    auto lower = (std::string(str(type)) + "(" + str(reg(field(16, 5))) + ")");
    if (shift == 0) {
      return emit((std::string(str(reg(rd))) + " = " + str(lower) + ";"));
    }
    auto upper = (std::string(str(type)) + "(" + str(reg(rn)) + ")");
    return emit((std::string(str(reg(rd))) + " = (" + str(lower) + " >> " +
                 str(shift) + ") | (" + str(upper) + " << " +
                 str(width - shift) + ");"));
  }
  auto division = bits & 0x7fe0fc00;
  if ((contains({0x1ac00800, 0x1ac00c00}, division)) && (rd != 31)) {
    auto wide = field(31, 1) == 1;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto left = (std::string(str(type)) + "(" + str(reg(rn)) + ")"),
         right = (std::string(str(type)) + "(" + str(reg(field(16, 5))) + ")");
    if (division == 0x1ac00800) {
      return emit((std::string(str(reg(rd))) + " = " + str(right) +
                   " == 0 ? 0 : " + str(left) + " / " + str(right) + ";"));
    }
    auto signedType = wide ? (std::string("long")) : (std::string("int"));
    auto minimum = wide ? (std::string("0x8000000000000000ul"))
                        : (std::string("0x80000000u"));
    return emit((std::string(str(reg(rd))) + " = " + str(right) +
                 " == 0 ? 0 : (" + str(left) + " == " + str(minimum) + " && " +
                 str(right) + " == ~" + str(type) + "(0)) ? " + str(left) +
                 " : " + str(type) + "(" + str(signedType) + "(" + str(left) +
                 ") / " + str(signedType) + "(" + str(right) + "));"));
  }
  auto variableShift = bits & 0x7fe0fc00;
  if ((contains({0x1ac02000, 0x1ac02400, 0x1ac02800, 0x1ac02c00},
                variableShift)) &&
      (rd != 31)) {
    auto wide = field(31, 1) == 1;
    auto width = wide ? 64 : 32;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto source = (std::string(str(type)) + "(" + str(reg(rn)) + ")");
    auto shift = (std::string("(uint(") + str(reg(field(16, 5))) + ") & " +
                  str(width - 1) + "u)");
    std::string value;
    switch (variableShift) {
    case 0x1ac02000:
      value = (std::string(str(source)) + " << " + str(shift));
      break;
    case 0x1ac02400:
      value = (std::string(str(source)) + " >> " + str(shift));
      break;
    case 0x1ac02800:
      value = (std::string(
                   str(wide ? (std::string("long")) : (std::string("int")))) +
               "(" + str(source) + ") >> " + str(shift));
      break;
    default:
      value = (std::string("(") + str(source) + " >> " + str(shift) + ") | (" +
               str(source) + " << ((0u - " + str(shift) + ") & " +
               str(width - 1) + "u))");
      break;
    }
    return emit((std::string(str(reg(rd))) + " = " + str(type) + "(" +
                 str(value) + ");"));
  }
  auto logicalRegister = bits & 0x7f000000;
  if ((contains({0x0a000000, 0x2a000000, 0x4a000000, 0x6a000000},
                logicalRegister)) &&
      (field(10, 6) < (field(31, 1) == 0 ? 32 : 64))) {
    auto wide = field(31, 1) == 1;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto width = wide ? 64 : 32;
    auto operation =
        Strings{(std::string("&")), (std::string("|")), (std::string("^")),
                (std::string("&"))}[int64_t(field(29, 2))];
    auto left = (std::string(str(type)) + "(" + str(reg(rn)) + ")");
    auto source = (std::string(str(type)) + "(" + str(reg(field(16, 5))) + ")");
    auto distance = field(10, 6);
    std::string shifted;
    switch (field(22, 2)) {
    case 0:
      shifted = (std::string("(") + str(source) + " << " + str(distance) + ")");
      break;
    case 1:
      shifted = (std::string("(") + str(source) + " >> " + str(distance) + ")");
      break;
    case 2:
      shifted = (std::string(str(type)) + "(" +
                 str(wide ? (std::string("long")) : (std::string("int"))) +
                 "(" + str(source) + ") >> " + str(distance) + ")");
      break;
    default:
      shifted = distance == 0
                    ? source
                    : (std::string("((") + str(source) + " >> " +
                       str(distance) + ") | (" + str(source) + " << " +
                       str(width - int64_t(distance)) + "))");
      break;
    }
    auto right =
        field(21, 1) == 0 ? shifted : (std::string("~") + str(shifted));
    auto result = (std::string(str(type)) + "(" + str(left) + " " +
                   str(operation) + " " + str(right) + ")");
    auto assign = rd == 31
                      ? (std::string(""))
                      : (std::string(str(reg(rd))) + " = " + str(result) + ";");
    if (logicalRegister == 0x6a000000) {
      return emit((std::string("z = (") + str(result) + " == 0); n = ((" +
                   str(result) + " >> " + str(width - 1) +
                   ") != 0); c = false; v = false;"),
                  assign);
    }
    return emit(assign);
  }
  if (((bits & 0x7f800000) == 0x72800000) && (rd != 31) &&
      (field(31, 1) == 1 || field(21, 2) < 2)) {
    auto shift = 16 * field(21, 2);
    auto mask = ~(uint64_t(0xffff) << shift);
    auto immediate = uint64_t(field(5, 16)) << shift;
    auto type =
        field(31, 1) == 0 ? (std::string("uint")) : (std::string("ulong"));
    return emit((std::string(str(reg(rd))) + " = " + str(type) + "((" +
                 str(reg(rd)) + " & " + str(mask) + "ul) | " + str(immediate) +
                 "ul);"));
  }
  if (((bits & 0xffe0f000) == 0x9a002000) && (rd != 31) && (rn != 31)) {
    // Guest pointers have no top-byte tags.
    return emit((std::string(str(reg(rd))) + " = " + str(reg(rn)) + " + (" +
                 str(reg(field(16, 5))) + " << " + str(field(10, 2)) + ");"));
  }
  if (((bits & 0x7fe0e000) == 0x1ac04000) && (rd != 31)) {
    auto operation = field(10, 3);
    auto width = 1 << (operation & 3);
    if (!((width == 8) == (field(31, 1) == 1))) {
      throw GuestError((std::string("Invalid CRC32 width")));
    }
    auto polynomial = operation < 4 ? (std::string("0xedb88320u"))
                                    : (std::string("0x82f63b78u"));
    return emit((std::string(str(reg(rd))) + " = guest_crc32(uint(" +
                 str(reg(rn)) + "), " + str(reg(field(16, 5))) + ", " +
                 str(width) + ", " + str(polynomial) + ");"));
  }
  auto wideningMultiply = bits & 0xffe00000;
  if ((contains({0x9b200000, 0x9ba00000}, wideningMultiply)) && (rd != 31)) {
    auto sign = wideningMultiply == 0x9b200000;
    auto operation =
        field(15, 1) == 0 ? (std::string("+")) : (std::string("-"));
    auto accumulator = reg(field(10, 5));
    auto lhs = (std::string(str(sign ? (std::string("long(int"))
                                     : (std::string("ulong(uint")))) +
                "(" + str(reg(rn)) + "))");
    auto rhs = (std::string(str(sign ? (std::string("long(int"))
                                     : (std::string("ulong(uint")))) +
                "(" + str(reg(field(16, 5))) + "))");
    return emit((std::string(str(reg(rd))) + " = " + str(accumulator) + " " +
                 str(operation) + " ulong(" + str(lhs) + " * " + str(rhs) +
                 ");"));
  }
  auto multiplyHigh = bits & 0xffe0fc00;
  if ((contains({0x9b407c00, 0x9bc07c00}, multiplyHigh)) && (rd != 31)) {
    auto lhs = reg(rn), rhs = reg(field(16, 5));
    auto high =
        (std::string("multiply_high(") + str(lhs) + ", " + str(rhs) + ")");
    auto result =
        multiplyHigh == 0x9b407c00
            ? (std::string(str(high)) + " - (" + str(lhs) + " >> 63) * " +
               str(rhs) + " - (" + str(rhs) + " >> 63) * " + str(lhs))
            : high;
    return emit((std::string(str(reg(rd))) + " = " + str(result) + ";"));
  }
  if (((bits & 0x7fe00000) == 0x1b000000) && (rd != 31)) {
    auto type =
        field(31, 1) == 1 ? (std::string("ulong")) : (std::string("uint"));
    auto operation =
        field(15, 1) == 0 ? (std::string("+")) : (std::string("-"));
    auto accumulator =
        (std::string(str(type)) + "(" + str(reg(field(10, 5))) + ")");
    auto left = (std::string(str(type)) + "(" + str(reg(rn)) + ")");
    auto right = (std::string(str(type)) + "(" + str(reg(field(16, 5))) + ")");
    return emit((std::string(str(reg(rd))) + " = " + str(type) + "(" +
                 str(accumulator) + " " + str(operation) + " " + str(left) +
                 " * " + str(right) + ");"));
  }
  auto shiftedArithmetic = bits & 0x7f200000;
  if ((contains({0x0b000000, 0x4b000000}, shiftedArithmetic)) &&
      (field(22, 2) < 3) && (field(10, 6) < (field(31, 1) == 0 ? 32 : 64))) {
    auto type =
        field(31, 1) == 0 ? (std::string("uint")) : (std::string("ulong"));
    auto signedType =
        field(31, 1) == 0 ? (std::string("int")) : (std::string("long"));
    auto operation = shiftedArithmetic == 0x0b000000 ? (std::string("+"))
                                                     : (std::string("-"));
    auto shift = field(22, 2) == 0 ? (std::string("<<")) : (std::string(">>"));
    auto operandType = field(22, 2) == 2 ? signedType : type;
    auto right = (std::string(str(type)) + "(" + str(operandType) + "(" +
                  str(reg(field(16, 5))) + ") " + str(shift) + " " +
                  str(field(10, 6)) + ")");
    return emit(rd == 31 ? (std::string(""))
                         : (std::string(str(reg(rd))) + " = " + str(type) +
                            "(" + str(type) + "(" + str(reg(rn)) + ") " +
                            str(operation) + " " + str(right) + ");"));
  }
  auto minmax = bits & 0x7fe0f000;
  if (minmax == 0x1ac06000) {
    auto wide = field(31, 1) != 0;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto operand = field(10, 1) == 0
                       ? (wide ? (std::string("long")) : (std::string("int")))
                       : type;
    auto function =
        field(11, 1) == 0 ? (std::string("max")) : (std::string("min"));
    return emit(rd == 31 ? (std::string(""))
                         : (std::string(str(reg(rd))) + " = " + str(type) +
                            "(" + str(function) + "(" + str(operand) + "(" +
                            str(reg(rn)) + "), " + str(operand) + "(" +
                            str(reg(field(16, 5))) + ")));"));
  }
  if (((bits & 0xfffffc00) == 0x93407c00) && (rd != 31)) {
    return emit((std::string(str(reg(rd))) + " = ulong(long(int(" +
                 str(reg(rn)) + ")));"));
  }
  auto extendedArithmetic = bits & 0x7fe00000;
  if ((contains({0x0b200000, 0x4b200000}, extendedArithmetic)) &&
      (field(10, 3) <= 4)) {
    auto type =
        field(31, 1) == 0 ? (std::string("uint")) : (std::string("ulong"));
    auto extensionType = Strings{
        (std::string("uchar")), (std::string("ushort")), (std::string("uint")),
        (std::string("ulong")), (std::string("char")),   (std::string("short")),
        (std::string("int")),   (std::string("long"))}[int64_t(field(13, 3))];
    auto rhs = (std::string(str(type)) + "(" + str(extensionType) + "(" +
                str(reg(field(16, 5))) + "))");
    auto operation = extendedArithmetic == 0x0b200000 ? (std::string("+"))
                                                      : (std::string("-"));
    return emit((std::string(str(reg(rd, true))) + " = " + str(type) + "(" +
                 str(reg(rn, true)) + " " + str(operation) + " (" + str(rhs) +
                 " << " + str(field(10, 3)) + "));"));
  }
  if ((bits & 0x1f800000) == 0x12000000) {
    auto width = field(31, 1) == 1 ? 64 : 32;
    const auto mask = translate_core::decode_logical_immediate_mask(
        field(22, 1), field(16, 6), field(10, 6), width);
    if (!mask) {
      throw GuestError((std::string("Reserved logical immediate")));
    }
    auto op =
        Strings{(std::string("&")), (std::string("|")), (std::string("^")),
                (std::string("&"))}[int64_t(field(29, 2))];
    auto source =
        width == 32 ? (std::string("uint(") + str(reg(rn)) + ")") : reg(rn);
    auto result = (std::string("(") + str(source) + " " + str(op) + " " +
                   str(*mask) + "ul)");
    auto assign = rd == 31
                      ? (std::string(""))
                      : (std::string(str(reg(rd))) + " = " + str(result) + ";");
    if ((bits & 0x60000000) == 0x60000000) {
      return emit((std::string("z = (") + str(result) + " == 0); n = ((" +
                   str(result) + " >> " + str(width - 1) +
                   ") != 0); c = false; v = false;"),
                  assign);
    }
    return emit(assign);
  }
  if ((bits & 0x7f800000) == 0x53000000) {
    auto width = field(31, 1) == 1 ? 64 : 32;
    auto rotation = int64_t(field(16, 6)), end = int64_t(field(10, 6));
    if (!(rotation < width && end < width && field(22, 1) == field(31, 1))) {
      throw GuestError((std::string("Reserved bitfield encoding")));
    }
    auto count = end >= rotation ? end - rotation + 1 : end + 1;
    auto mask = count == 64 ? UINT64_MAX : (uint64_t(1) << count) - 1;
    auto source = reg(rn);
    auto result = end >= rotation
                      ? (std::string("((") + str(source) + " >> " +
                         str(rotation) + ") & " + str(mask) + "ul)")
                      : (std::string("((") + str(source) + " & " + str(mask) +
                         "ul) << " + str(width - rotation) + ")");
    return emit(rd == 31
                    ? (std::string(""))
                    : (std::string(str(reg(rd))) + " = " + str(result) + ";"));
  }
  if (((bits & 0x7f800000) == 0x33000000) && (field(22, 1) == field(31, 1)) &&
      (rd != 31)) {
    auto wide = field(31, 1) == 1;
    auto width = wide ? 64 : 32;
    auto rotation = int64_t(field(16, 6)), end = int64_t(field(10, 6));
    if (!(rotation < width && end < width)) {
      throw GuestError((std::string("Reserved bitfield merge encoding")));
    }
    auto count = end >= rotation ? end - rotation + 1 : end + 1;
    auto mask = count == 64 ? UINT64_MAX : (uint64_t(1) << count) - 1;
    auto position = end >= rotation ? 0 : width - rotation;
    auto source = reg(rn);
    auto extracted = end >= rotation
                         ? (std::string("((") + str(source) + " >> " +
                            str(rotation) + ") & " + str(mask) + "ul)")
                         : (std::string("((") + str(source) + " & " +
                            str(mask) + "ul) << " + str(position) + ")");
    return emit((std::string(str(reg(rd))) + " = " +
                 str(wide ? (std::string("ulong")) : (std::string("uint"))) +
                 "((" + str(reg(rd)) + " & ~" + str(mask << position) +
                 "ul) | " + str(extracted) + ");"));
  }
  if (((bits & 0x7f800000) == 0x13000000) && (field(22, 1) == field(31, 1)) &&
      (rd != 31)) {
    auto wide = field(31, 1) == 1;
    auto width = wide ? 64 : 32;
    auto rotation = int64_t(field(16, 6)), end = int64_t(field(10, 6));
    if (!(rotation < width && end < width)) {
      throw GuestError((std::string("Reserved signed bitfield encoding")));
    }
    auto count = end >= rotation ? end - rotation + 1 : end + 1;
    auto mask = count == 64 ? UINT64_MAX : (uint64_t(1) << count) - 1;
    auto position = end >= rotation ? 0 : width - rotation;
    auto source = reg(rn);
    auto extracted = end >= rotation
                         ? (std::string("((") + str(source) + " >> " +
                            str(rotation) + ") & " + str(mask) + "ul)")
                         : (std::string("((") + str(source) + " & " +
                            str(mask) + "ul) << " + str(position) + ")");
    auto fill = width - (count + position);
    auto type = wide ? (std::string("ulong")) : (std::string("uint")),
         signedType = wide ? (std::string("long")) : (std::string("int"));
    return emit((std::string(str(reg(rd))) + " = " + str(type) + "(" +
                 str(signedType) + "(" + str(type) + "(" + str(extracted) +
                 ") << " + str(fill) + ") >> " + str(fill) + ");"));
  }
  auto vector = [&](uint32_t index) -> std::string {
    return (std::string("ulong2(x[") + str(806 + 2 * index) + "], x[" +
            str(807 + 2 * index) + "])");
  };
  auto assignVector = [&](std::string expression) -> Instruction {
    Strings code;
    if (legacySIMDDataProcessing) code.push_back(streamingIllegal);
    code.push_back("{ ulong2 value = " + str(expression) + "; x[" +
        str(806 + 2 * rd) + "] = value[0]; x[" + str(807 + 2 * rd) +
        "] = value[1]; }");
    code.push_back("for (uint lane = 0u; lane < 6u; ++lane) x[" +
        str(guestSMEZStart) + " + " + str(rd * guestSMEZStride) +
        "u + lane] = 0ul;");
    Instruction instruction{std::move(code), {next}};
    for (auto& line : instruction.code) {
      replace_all(line, "x[34] = 2;", "x[33] = " + str(pc) + "ul; x[34] = 2;");
    }
    return instruction;
  };
  if (auto lowered = lower_neon(bits, pc)) {
    lowered->code.insert(lowered->code.begin(), streamingIllegal);
    lowered->code.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
        str(guestSMEZStart) + " + " + str(rd * guestSMEZStride) +
        "u + lane] = 0ul;");
    return *lowered;
  }
  if ((bits & 0xff3ffc00) == 0x5e31b800) {
    const auto source = vector(rn);
    return emit((std::string("{ ulong2 source = ") + str(source) +
                 "; x[" + str(806 + 2 * rd) + "] = source[0] + source[1]; x[" +
                 str(807 + 2 * rd) + "] = 0ul; }"));
  }
  if ((bits & 0xbf3ffc00) == 0x0e212800) {
    const auto sourceWidth = 16 << field(22, 2);
    if (sourceWidth >= 128) {
      throw GuestError((std::string("Invalid XTN arrangement")));
    }
    const auto destinationWidth = sourceWidth / 2;
    const auto sourceLanes = 128 / sourceWidth;
    const auto top = field(30, 1) != 0;
    const auto destinationBase = top ? 64 / destinationWidth : 0;
    const auto initial = top ? (std::string("ulong2(") +
                                    str(vector(rd)) + "[0], 0ul)")
                             : std::string("ulong2(0)");
    return emit((std::string("{ ulong2 source = ") + str(vector(rn)) +
                 ", value = " + initial + ";\n              for (uint lane = 0; lane < " +
                 str(sourceLanes) + "; ++lane)\n                  lane_add(value, lane + " +
                 str(destinationBase) + ", " + str(destinationWidth) +
                 ", lane_read(source, lane, " + str(sourceWidth) + "));\n              x[" +
                 str(806 + 2 * rd) + "] = value[0]; x[" +
                 str(807 + 2 * rd) + "] = value[1]; }"));
  }
  if ((bits & 0xbf20fc00) == 0x2e20a400) {
    const auto width = 8 << field(22, 2);
    if (width >= 64) {
      throw GuestError((std::string("Invalid UMAXP arrangement")));
    }
    const auto lanes = (field(30, 1) == 0 ? 64 : 128) / width;
    const auto left = vector(rn);
    const auto right = vector(field(16, 5));
    return emit((std::string("{ ulong2 left = ") + str(left) +
                 ", right = " + right + ", value = ulong2(0);\n              for (uint lane = 0; lane < " +
                 str(lanes) + "; ++lane) {\n                  ulong2 source = lane < " +
                 str(lanes / 2) + " ? left : right;\n                  uint pair = (lane % " +
                 str(lanes / 2) + ") * 2;\n                  ulong a = lane_read(source, pair, " +
                 str(width) + ");\n                  ulong b = lane_read(source, pair + 1, " +
                 str(width) + ");\n                  lane_add(value, lane, " +
                 str(width) + ", a > b ? a : b);\n              }\n              x[" +
                 str(806 + 2 * rd) + "] = value[0]; x[" +
                 str(807 + 2 * rd) + "] = value[1]; }"));
  }
  if (auto lowered = lower_vector_crypto(bits, pc)) {
    return *lowered;
  }
  if ((bits & 0xbfe08400) == 0x2e000000) {
    auto lanes = field(30, 1) == 0 ? 8 : 16;
    auto start = int64_t(field(11, 4));
    if (!(start < lanes)) {
      throw GuestError((std::string("Invalid vector extract offset")));
    }
    return emit((
        std::string("\n            { ulong2 first = ") + str(vector(rn)) +
        ", second = " + str(vector(field(16, 5))) +
        ", value = ulong2(0);\n              for (uint lane = 0; lane < " +
        str(lanes) + "; ++lane) {\n                  uint index = lane + " +
        str(start) + ";\n                  ulong byte = index < " + str(lanes) +
        " ? lane_read(first, index, 8)\n                                       "
        "          : lane_read(second, index - " +
        str(lanes) +
        ", 8);\n                  lane_add(value, lane, 8, byte);\n            "
        "  }\n              x[" +
        str(806 + 2 * rd) + "] = value[0]; x[" + str(807 + 2 * rd) +
        "] = value[1]; }\n            "));
  }
  if ((bits & 0xbfe08c00) == 0x0e000000) {
    auto count = int64_t(field(13, 2)) + 1;
    std::string table;
    for (int i = 0; i < count; ++i) {
      if (i)
        table += ", ";
      table += vector((rn + i) & 31);
    }
    auto indices = vector(field(16, 5));
    auto original = field(12, 1) == 0 ? (std::string("ulong2(0)")) : vector(rd);
    auto lanes = field(30, 1) == 0 ? 8 : 16;
    return emit(
        (std::string("\n            { ulong2 table[") + str(count) + "] = { " +
         str(table) + " };\n              ulong2 indices = " + str(indices) +
         ", original = " + str(original) +
         ", value = ulong2(0);\n              for (uint lane = 0; lane < " +
         str(lanes) +
         "; ++lane) {\n                  uint index = uint(lane_read(indices, "
         "lane, 8));\n                  ulong byte = index < " +
         str(count * 16) +
         " ? lane_read(table[index / 16], index % 16, 8)\n                     "
         "                                 : lane_read(original, lane, 8);\n   "
         "               lane_add(value, lane, 8, byte);\n              }\n    "
         "          x[" +
         str(806 + 2 * rd) + "] = value[0]; x[" + str(807 + 2 * rd) +
         "] = value[1]; }\n            "));
  }
  if ((bits & 0xbf3ffc00) == 0x0e205800) {
    auto lanes = field(30, 1) == 0 ? 8 : 16;
    return emit((std::string("{ ulong2 source = ") + str(vector(rn)) +
                         ", value = ulong2(0);\n              for (uint lane = 0; lane < " +
                         str(lanes) +
                         "; ++lane)\n                  lane_add(value, lane, 8, "
                         "popcount(uint(lane_read(source, lane, 8))));\n              x[" +
                         str(806 + 2 * rd) + "] = value[0]; x[" +
                         str(807 + 2 * rd) + "] = value[1]; }"));
  }
  if ((bits & 0xbf3ffc00) == 0x0e200800) {
    auto width = 8 << field(22, 2);
    if (!(width < 64)) {
      throw GuestError((std::string("Invalid REV64 arrangement")));
    }
    auto lanes = (field(30, 1) == 0 ? 64 : 128) / int64_t(width);
    return emit(
        (std::string("\n            { ulong2 source = ") + str(vector(rn)) +
         ", value = ulong2(0);\n              for (uint lane = 0; lane < " +
         str(lanes) + "; ++lane)\n                  lane_add(value, lane, " +
         str(width) + ", lane_read(source, lane ^ " + str(64 / width - 1) +
         ", " + str(width) + "));\n              x[" + str(806 + 2 * rd) +
         "] = value[0]; x[" + str(807 + 2 * rd) +
         "] = value[1]; }\n            "));
  }
  if ((bits & 0xfffffc00) == 0x6e200800) {
    auto source = vector(rn);
    return assignVector(
        (std::string("\n            ((") + str(source) +
         " & 0x000000ff000000fful) << 24) |\n            ((" + str(source) +
         " & 0x0000ff000000ff00ul) << 8) |\n            ((" + str(source) +
         " >> 8) & 0x0000ff000000ff00ul) |\n            ((" + str(source) +
         " >> 24) & 0x000000ff000000fful)\n            "));
  }
  if ((bits & 0xffe0fc00) == 0x4e001c00) {
    auto immediate = field(16, 5);
    if (!(immediate != 0 && ctz(immediate) < 4)) {
      throw GuestError((std::string("Invalid vector INS element size")));
    }
    auto width = 8 << ctz(immediate);
    auto lane = int64_t(immediate) >> (ctz(immediate) + 1);
    auto bit = width * lane;
    auto slot = int64_t(806 + 2 * rd) + bit / 64;
    auto shift = bit % 64;
    auto mask = width == 64 ? UINT64_MAX : (uint64_t(1) << width) - 1;
    return emit((std::string("x[") + str(slot) + "] = (x[" + str(slot) +
                 "] & ~" + str(mask << shift) + "ul) | ((" + str(reg(rn)) +
                 " & " + str(mask) + "ul) << " + str(shift) + ");"));
  }
  auto vectorBits = field(30, 1) == 1 ? 128 : 64;
  auto floatingVectorImmediate = bits & 0xbf20fc00;
  if (floatingVectorImmediate == 0x0f00f400 ||
      floatingVectorImmediate == 0x2f00f400) {
    auto wideElement = floatingVectorImmediate == 0x2f00f400;
    if (wideElement && vectorBits != 128) {
      throw GuestError("Invalid 64-bit vector floating-point immediate arrangement");
    }
    auto immediate = (field(16, 3) << 5) | field(5, 5);
    auto fraction = wideElement ? 52u : 23u;
    auto exponentBits = wideElement ? 11u : 8u;
    auto repeated = (immediate >> 6) & 1;
    auto exponent = ((repeated ^ 1) << (exponentBits - 1)) |
                    (repeated ? ((uint64_t(1) << (exponentBits - 1)) - 4) : 0) |
                    ((immediate >> 4) & 3);
    auto value = (uint64_t(immediate >> 7) << (fraction + exponentBits)) |
                 (exponent << fraction) |
                 (uint64_t(immediate & 15) << (fraction - 4));
    return assignVector((std::string("vector_dup(") + str(value) + ", " +
                         str(wideElement ? 64 : 32) + ", " + str(vectorBits) +
                         ")"));
  }
  if ((bits & 0x9f80fc00) == 0x0f00a400 && field(19, 4) != 0) {
    auto immediate = int64_t(field(16, 7));
    if (!((immediate >= 8 && immediate < 64))) {
      throw GuestError((std::string("Invalid widening shift immediate")));
    }
    auto width = 1 << (63 - __builtin_clzll(immediate));
    auto shift = immediate - width;
    auto offset = vectorBits == 128 ? 64 / width : 0;
    auto sign = field(29, 1) == 0 ? uint64_t(1) << (width - 1) : 0;
    return emit(
        (std::string("\n            { ulong2 source = ") + str(vector(rn)) +
         ", result = ulong2(0);\n              for (uint lane = 0; lane < " +
         str(64 / width) +
         "; ++lane) {\n                  ulong value = lane_read(source, lane "
         "+ " +
         str(offset) + ", " + str(width) +
         ");\n                  ulong extended = (value ^ " + str(sign) +
         "ul) - " + str(sign) +
         "ul;\n                  lane_add(result, lane, " + str(2 * width) +
         ", extended << " + str(shift) +
         ");\n              }\n              x[" + str(806 + 2 * rd) +
         "] = result[0]; x[" + str(807 + 2 * rd) +
         "] = result[1]; }\n            "));
  }
  if (auto lowered = vector_ops::lower_widening(bits, pc)) {
    return *lowered;
  }
  if ((bits & 0xbf20fc00) == 0x2e20c000) {
    auto width = 8 << field(22, 2);
    return assignVector((std::string("vector_long(ulong2(0), ") +
                         str(vector(rn)) + ", " + str(vector(field(16, 5))) +
                         ", " + str(width) + ", " + str(vectorBits) +
                         ", false, false, false)"));
  }
  if ((bits & 0xbf20fc00) == 0x2e208000) {
    auto width = 8 << field(22, 2);
    auto top = field(30, 1) == 1;
    return assignVector(
        (std::string("vector_long(") + str(vector(rd)) + ", " +
         str(vector(rn)) + ", " + str(vector(field(16, 5))) + ", " +
         str(width) + ", " + str(vectorBits) + ", true, " +
         str(top ? (std::string("true")) : (std::string("false"))) +
         ", false)"));
  }
  if ((bits & 0xbf3ffc00) == 0x2e303800) {
    auto sourceWidth = 8 << field(22, 2);
    auto destinationWidth = sourceWidth * 2;
    return assignVector((std::string("vector_reduce_long(") + str(vector(rn)) +
                         ", " + str(sourceWidth) + ", " +
                         str(destinationWidth) + ", " + str(vectorBits) + ")"));
  }
  if ((bits & 0xbf20fc00) == 0x2e200000) {
    auto width = 8 << field(22, 2);
    return assignVector((std::string("vector_add_long(") + str(vector(rn)) +
                         ", " + str(vector(field(16, 5))) + ", " + str(width) +
                         ", " + str(vectorBits) + ", false)"));
  }
  if ((bits & 0xbf20fc00) == 0x0e003800) {
    auto width = 8 << field(22, 2);
    return assignVector((std::string("vector_zip1(") + str(vector(rn)) + ", " +
                         str(vector(field(16, 5))) + ", " + str(width) + ", " +
                         str(vectorBits) + ")"));
  }
  if ((bits & 0xff20fc00) == 0x2f20a000) {
    auto width = 8 << field(22, 2);
    auto lane = (field(11, 1) << 1) | field(21, 1);
    return assignVector((std::string("vector_long(ulong2(0), ") +
                         str(vector(rn)) + ", vector_dup(lane_read(" +
                         str(vector(field(16, 5))) + ", " + str(lane) + ", " +
                         str(width) + "), " + str(width) + ", " +
                         str(vectorBits) + "), " + str(width) + ", " +
                         str(vectorBits) + ", false, false, false)"));
  }
  if ((bits & 0xff20fc00) == 0x2f004000) {
    auto width = 8 << field(22, 2);
    auto lane = field(11, 1) | (field(21, 1) << 1);
    return assignVector((std::string("vector_mla(") + str(vector(rd)) + ", " +
                         str(vector(rn)) + ", vector_dup(lane_read(" +
                         str(vector(field(16, 5))) + ", " + str(lane) + ", " +
                         str(width) + "), " + str(width) + ", " +
                         str(vectorBits) + "), " + str(width) + ", " +
                         str(vectorBits) + ", true)"));
  }
  if ((bits & 0xffe08400) == 0x6e000400) {
    auto immediate = field(16, 5);
    auto sourceImmediate = field(11, 4);
    if (!(immediate != 0 && ctz(immediate) < 4)) {
      throw GuestError((std::string("Invalid SIMD INS lane encoding")));
    }
    auto width = 8 << ctz(immediate);
    auto destinationLane = int64_t(immediate >> (ctz(immediate) + 1));
    auto sourceLane = int64_t(sourceImmediate >> ctz(immediate));
    auto destinationBit = destinationLane * width,
         sourceBit = sourceLane * width;
    auto dslot = int64_t(806 + 2 * rd) + destinationBit / 64;
    auto sslot = int64_t(806 + 2 * rn) + sourceBit / 64;
    auto mask = width == 64 ? UINT64_MAX : (uint64_t(1) << width) - 1;
    return emit((std::string("x[") + str(dslot) + "] = (x[" + str(dslot) +
                 "] & ~(" + str(mask) + "ul << " + str(destinationBit % 64) +
                 ")) | ((x[" + str(sslot) + "] >> " + str(sourceBit % 64) +
                 " & " + str(mask) + "ul) << " + str(destinationBit % 64) +
                 ");"));
  }
  if ((bits & 0xbfe0fc00) == 0x0e002c00) {
    auto immediate = field(16, 5);
    auto wide = field(30, 1) != 0;
    if (!(immediate != 0 && ctz(immediate) < (wide ? 3 : 2))) {
      throw GuestError((std::string("Invalid SMOV lane encoding")));
    }
    auto width = 8 << ctz(immediate);
    auto lane = immediate >> (ctz(immediate) + 1);
    auto sign = uint64_t(1) << (width - 1);
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    return rd == 31 ? emit()
                    : emit((std::string(str(reg(rd))) + " = " + str(type) +
                            "((lane_read(" + str(vector(rn)) + ", " +
                            str(lane) + ", " + str(width) + ") ^ " + str(sign) +
                            "ul) - " + str(sign) + "ul);"));
  }
  if ((bits & 0xbfe0fc00) == 0x0e003c00) {
    auto immediate = field(16, 5);
    if (!immediate || ctz(immediate) >= 4)
      throw GuestError("Invalid UMOV lane encoding");
    auto width = 8 << ctz(immediate);
    auto lane = immediate >> (ctz(immediate) + 1);
    auto sourceBit = int64_t(lane) * width;
    auto value =
        (std::string("((x[") + str(806 + 2 * rn + uint32_t(sourceBit / 64)) +
         "] >> " + str(sourceBit % 64) + ") & " +
         str(width == 64
                 ? (std::string("~0ul"))
                 : (std::string(str((uint64_t(1) << width) - 1)) + "ul")) +
         ")");
    return emit(rd == 31 ? (std::string(""))
                         : (std::string(str(reg(rd))) + " = " +
                            str(width == 64 ? (std::string("ulong"))
                                            : (std::string("uint"))) +
                            str(value) + ";"));
  }
  auto scalarCopy = (bits & 0xffe0fc00) == 0x5e000400;
  if (scalarCopy || (bits & 0xbfe0fc00) == 0x0e000400) {
    auto immediate = field(16, 5);
    if (!(immediate != 0 && ctz(immediate) < 4)) {
      throw GuestError((std::string("Invalid SIMD lane copy")));
    }
    auto width = 8 << ctz(immediate);
    if (!(scalarCopy || width < 64 || vectorBits == 128)) {
      throw GuestError((std::string("Invalid vector DUP arrangement")));
    }
    auto lane = immediate >> (ctz(immediate) + 1);
    auto value = (std::string("lane_read(") + str(vector(rn)) + ", " +
                  str(lane) + ", " + str(width) + ")");
    return assignVector(scalarCopy
                            ? (std::string("ulong2(") + str(value) + ", 0ul)")
                            : (std::string("vector_dup(") + str(value) + ", " +
                               str(width) + ", " + str(vectorBits) + ")"));
  }
  if ((bits & 0xbfe0fc00) == 0x0e000c00) {
    auto immediate = field(16, 5);
    if (!(immediate != 0 && ctz(immediate) < 4)) {
      throw GuestError((std::string("Invalid vector DUP element size")));
    }
    auto width = 8 << ctz(immediate);
    if (!(width < 64 || vectorBits == 128)) {
      throw GuestError((std::string("Invalid vector DUP arrangement")));
    }
    return assignVector((std::string("vector_dup(") + str(reg(rn)) + ", " +
                         str(width) + ", " + str(vectorBits) + ")"));
  }
  // PSTATE.DIT has no spare per-thread slot, so it lives in FPSR bit 24 (RES0
  // in FPSR). MRS/MSR FPSR below hide and preserve that bit. AArch64 FPSR keeps
  // only QC (27) and the cumulative flags; NZCV (31:28) read as zero natively.
  if ((bits & 0xfffffeff) == 0xd503405f) {
    return emit("x[" + str(guestFPSR) + "] = (x[" + str(guestFPSR) +
                "] & ~(1ul << 24)) | " + (field(8, 1) ? "(1ul << 24)" : "0ul") + ";");
  }
  switch (bits & 0xffffffe0) {
  case 0xd53b42a0:
    return emit(rd == 31 ? "" : reg(rd) + " = x[" + str(guestFPSR) + "] & (1ul << 24);");
  case 0xd51b42a0:
    return emit("x[" + str(guestFPSR) + "] = (x[" + str(guestFPSR) + "] & ~(1ul << 24)) | (" +
                reg(rd) + " & (1ul << 24));");
  case 0xd53b4200:
    return emit(rd == 31 ? "" : reg(rd) + " = (ulong(n) << 31) | (ulong(z) << 30) | (ulong(c) << 29) | (ulong(v) << 28);");
  case 0xd51b4200:
    return emit("n = (" + reg(rd) + " & (1ul << 31)) != 0; z = (" +
                reg(rd) + " & (1ul << 30)) != 0; c = (" + reg(rd) +
                " & (1ul << 29)) != 0; v = (" + reg(rd) +
                " & (1ul << 28)) != 0;");
  case 0xd53b4400:
  case 0xd53b4420: {
    auto slot = (bits & 32) == 0 ? guestFPCR : guestFPSR;
    return emit(rd == 31 ? "" : reg(rd) + " = x[" + str(slot) + "]" +
                ((bits & 32) == 0 ? "" : " & 0x0800009ful") + ";");
  }
  case 0xd51b4400:
  case 0xd51b4420: {
    bool fpcr = (bits & 32) == 0;
    if (fpcr) {
      return emit("x[" + str(guestFPCR) + "] = " + reg(rd) + " & 0x03c00003ul;");
    }
    return emit("x[" + str(guestFPSR) + "] = (" + reg(rd) + " & 0x0800009ful) | (x[" +
                str(guestFPSR) + "] & (1ul << 24));");
  }
  default:
    break;
  }
  // Scalar FP type field: 0 single, 1 double, 3 half. Returns the MSL format code.
  auto fpFormat = [&](uint32_t type) -> int {
    return type == 0 ? 0 : type == 1 ? 1 : type == 3 ? 2 : -1;
  };
  if ((bits & 0x7f3e0000) == 0x1e020000 && (field(16, 3) == 2 || field(16, 3) == 3) &&
      field(15, 1) >= (field(31, 1) ? 0u : 1u) && fpFormat(field(22, 2)) >= 0) {
    const int format = fpFormat(field(22, 2));
    const bool wide = field(31, 1) == 1;
    const bool unsignedValue = field(16, 1) == 1;
    const uint32_t fixedBits = 64 - field(10, 6);
    const std::string raw = reg(rn);
    const std::string source = wide ? raw
        : unsignedValue ? "ulong(uint(" + raw + "))" : "ulong(long(int(" + raw + ")))";
    const std::string negative = unsignedValue ? "false" : "(long(" + source + ") < 0)";
    return assignVector("ulong2(fp_from_integer((" + negative + ") ? 0ul - " + source + " : " +
                        source + ", (" + negative + ") ? 1ul : 0ul, " + str(fixedBits) + "u, " +
                        str(format) + "u, x), 0ul)");
  }
  if ((bits & 0x7f3e0000) == 0x1e180000 && field(15, 1) >= (field(31, 1) ? 0u : 1u) &&
      fpFormat(field(22, 2)) >= 0) {
    const int format = fpFormat(field(22, 2));
    const uint32_t fixedBits = 64 - field(10, 6);
    const std::string value = "fp_to_integer_fixed(x[" + str(806 + 2 * rn) + "], " + str(format) +
                              "u, " + (field(31, 1) ? "64u" : "32u") + ", " +
                              (field(16, 1) ? "true" : "false") + ", 3u, " + str(fixedBits) +
                              "u, x)";
    return rd == 31 ? emit() : emit(std::string(str(reg(rd))) + " = " + value + ";");
  }
  if ((bits & 0x7f3efc00) == 0x1e220000 && fpFormat(field(22, 2)) == 2) {
    const bool wide = field(31, 1) == 1;
    const bool unsignedValue = field(16, 1) == 1;
    const std::string raw = reg(rn);
    const std::string source = wide ? raw
        : unsignedValue ? "ulong(uint(" + raw + "))" : "ulong(long(int(" + raw + ")))";
    const std::string negative = unsignedValue ? "false" : "(long(" + source + ") < 0)";
    return assignVector("ulong2(fp_from_integer((" + negative + ") ? 0ul - " + source + " : " +
                        source + ", (" + negative + ") ? 1ul : 0ul, 0u, 2u, x), 0ul)");
  }
  if ((bits & 0x7f3efc00) == 0x1e220000) {
    auto wide = field(31, 1) == 1;
    auto unsignedValue = field(16, 1) == 1;
    auto doubleValue = field(22, 1) == 1;
    auto source =
        wide ? reg(rn)
             : (unsignedValue
                    ? (std::string("ulong(uint(") + str(reg(rn)) + "))")
                    : (std::string("ulong(long(int(") + str(reg(rn)) + ")))"));
    auto negative = unsignedValue
                        ? (std::string("false"))
                        : (std::string("(long(") + str(source) + ") < 0)");
    return assignVector((std::string("ulong2(integer_to_float(") + str(source) +
                         ", " + str(negative) + ", " +
                         str(doubleValue ? 52 : 23) + "u, x), 0ul)"));
  }
  if ((bits & 0xff3ffc00) == 0x1e24c000 && field(22, 2) <= 1) {
    const auto format = field(22, 2);
    if (format > 1) {
      throw GuestError("Unsupported scalar FRINTP format");
    }
    const auto source = "x[" + str(806 + 2 * rn) + "]";
    return assignVector("ulong2(fp_round_positive(" + source + ", " +
                         (format == 1 ? "true" : "false") + ", x), 0ul)");
  }
  if ((bits & 0xff20fc00) == 0x1e202000 && (bits & 7) == 0) {
    const int format = fpFormat(field(22, 2));
    const bool zero = field(3, 1) != 0;
    if (format < 0 || (zero && field(16, 5) != 0)) {
      throw GuestError("Unsupported scalar floating-point compare encoding");
    }
    const auto left = "x[" + str(806 + 2 * rn) + "]";
    const auto right = zero ? "0ul" : "x[" + str(806 + 2 * field(16, 5)) + "]";
    const auto flags = "fp_compare(" + left + ", " + right + ", " +
                       str(format) + "u, " +
                       (field(4, 1) != 0 ? "true" : "false") + ", x)";
    return emit("{ uint fp_flags = " + flags + "; n = (fp_flags & 8u) != 0; " +
                 "z = (fp_flags & 4u) != 0; c = (fp_flags & 2u) != 0; " +
                 "v = (fp_flags & 1u) != 0; }");
  }
  if ((bits & 0xff200c00) == 0x1e200400) {
    const int format = fpFormat(field(22, 2));
    const auto condition = conditions[field(12, 4)];
    if (format < 0 || !condition) {
      throw GuestError("Unsupported conditional floating-point compare encoding");
    }
    const auto left = "x[" + str(806 + 2 * rn) + "]";
    const auto right = "x[" + str(806 + 2 * field(16, 5)) + "]";
    const auto flags = "fp_compare(" + left + ", " + right + ", " +
                       str(format) + "u, " +
                       (field(4, 1) != 0 ? "true" : "false") + ", x)";
    return emit("{ uint fp_flags = (" + str(condition) + ") ? " + flags +
                 " : " + str(field(0, 4)) + "u; " +
                 "n = (fp_flags & 8u) != 0; z = (fp_flags & 4u) != 0; " +
                 "c = (fp_flags & 2u) != 0; v = (fp_flags & 1u) != 0; }");
  }
  if ((bits & 0xff20fc00) == 0x1e201800) {
    const int format = fpFormat(field(22, 2));
    if (format < 0) {
      throw GuestError("Unsupported scalar floating-point divide format");
    }
    auto left = "x[" + str(806 + 2 * rn) + "]";
    auto right = "x[" + str(806 + 2 * field(16, 5)) + "]";
    return assignVector("ulong2(fp_divide(" + left + ", " + right + ", " +
                         str(format) + "u, x), 0ul)");
  }
  if ((bits & 0xff201fe0) == 0x1e201000) {
    const auto format = field(22, 2);
    if (format == 2)
      throw GuestError("Unsupported floating-point immediate format");
    const uint64_t immediate = field(13, 8);
    const unsigned fraction = format == 1 ? 52 : format == 3 ? 10 : 23;
    const unsigned exponentBits = format == 1 ? 11 : format == 3 ? 5 : 8;
    const uint64_t repeated = (immediate >> 6) & 1;
    // VFPExpandImm: inverted exponent top bit, repeated bit 6, then bits 5:4.
    const uint64_t exponent =
        ((repeated ^ 1) << (exponentBits - 1)) |
        (repeated ? ((uint64_t(1) << (exponentBits - 1)) - 4) : 0) |
        ((immediate >> 4) & 3);
    const uint64_t value = ((immediate >> 7) << (fraction + exponentBits)) |
                           (exponent << fraction) |
                           ((immediate & 15) << (fraction - 4));
    return assignVector("ulong2(" + str(value) + "ul, 0ul)");
  }
  if ((bits & 0xff200c00) == 0x1e200800 && field(12, 4) != 1) {
    const int format = fpFormat(field(22, 2));
    const auto operation = field(12, 4);
    if (format < 0 || (operation > 8 && operation != 8))
      throw GuestError("Unsupported scalar floating-point arithmetic encoding");
    const auto left = "x[" + str(806 + 2 * rn) + "]";
    const auto right = "x[" + str(806 + 2 * field(16, 5)) + "]";
    const std::string wide = str(format) + "u";
    const std::string call = (operation >= 4 && operation <= 7) ? "fp_extreme(" : "fp_arithmetic(";
    return assignVector("ulong2(" + call + str(operation) + "u, " + left + ", " +
                        right + ", " + wide + ", x), 0ul)");
  }
  if ((bits & 0xff207c00) == 0x1e204000) {
    const int format = fpFormat(field(22, 2));
    const auto opcode = field(15, 6);
    const auto source = "x[" + str(806 + 2 * rn) + "]";
    const std::string wide = str(format) + "u";
    if (field(22, 2) <= 1 && format >= 0 && opcode >= 16 && opcode <= 19) {
      const uint32_t destinationWidth = opcode >= 18 ? 64U : 32U;
      const uint32_t mode = opcode == 16 || opcode == 18 ? 3U : 5U;
      return assignVector("ulong2(fp_round_to_fixed_precision(" + source + ", " + wide +
                          ", " + str(destinationWidth) + "u, " + str(mode) + "u, x), 0ul)");
    }
    if (format >= 0 && opcode == 0) {
      const std::string mask = format == 1 ? "" : format == 2 ? " & 0xfffful" : " & 0xfffffffful";
      return assignVector("ulong2(" + source + mask + ", 0ul)");
    }
    if (format >= 0 && opcode == 1) {
      const std::string clear = format == 1 ? "0x7ffffffffffffffful"
                                : format == 2 ? "0x7ffful" : "0x7ffffffful";
      return assignVector("ulong2(" + source + " & " + clear + ", 0ul)");
    }
    if (format >= 0 && opcode == 3)
      return assignVector("ulong2(fp_square_root(" + source + ", " + wide + ", x), 0ul)");
    if (format >= 0 && opcode >= 8 && opcode <= 15 && opcode != 13) {
      const uint32_t mode = opcode == 12 ? 4 : opcode == 14 || opcode == 15 ? 5 : opcode - 8;
      return assignVector("ulong2(fp_round_to_integral(" + source + ", " + str(mode) +
                          "u, " + (opcode == 14 ? "true" : "false") + ", " + wide + ", x), 0ul)");
    }
  }
  if ((bits & 0x7f20fc00) == 0x1e200000 && ((field(16, 3)) <= 1 || field(16, 3) == 4 || field(16, 3) == 5)) {
    const int format = fpFormat(field(22, 2));
    const auto rmode = field(19, 2);
    const auto opcode = field(16, 3);
    const bool ties_away = opcode >= 4;
    if (format < 0 || (ties_away && rmode != 0))
      throw GuestError("Unsupported floating-point to integer conversion");
    const uint32_t mode = ties_away ? 4 : rmode == 0 ? 0 : rmode == 1 ? 1 : rmode == 2 ? 2 : 3;
    const std::string value = "fp_to_integer(x[" + str(806 + 2 * rn) + "], " +
                              str(format) + "u, " +
                              (field(31, 1) ? "true" : "false") + ", " +
                              ((opcode & 1) ? "true" : "false") + ", " + str(mode) + "u, x)";
    return rd == 31 ? emit() : emit(std::string(str(reg(rd))) + " = " + value + ";");
  }
  if ((bits & 0xfffffc00) == 0x1e7e0000) {
    const auto source = "x[" + str(806 + 2 * rn) + "]";
    const auto value = "fp_javascript_to_int32(" + source + ", x)";
    return rd == 31 ? emit(value + ";")
                    : emit(std::string(str(reg(rd))) + " = uint(" + value + ");");
  }
  if ((bits & 0xff200c00) == 0x1e200c00) {
    const int format = fpFormat(field(22, 2));
    const auto condition = conditions[field(12, 4)];
    if (format < 0 || !condition)
      throw GuestError("Unsupported scalar FCSEL encoding");
    const auto left = "x[" + str(806 + 2 * rn) + "]";
    const auto right = "x[" + str(806 + 2 * field(16, 5)) + "]";
    const std::string mask = format == 1 ? "" : format == 2 ? " & 0xfffful" : " & 0xfffffffful";
    return assignVector("ulong2(((" + str(condition) + ") ? " + left + " : " + right + ")" +
                        mask + ", 0ul)");
  }
  if ((bits & 0xff000000) == 0x1f000000) {
    const int format = fpFormat(field(22, 2));
    if (format < 0) throw GuestError("Unsupported scalar fused multiply-add format");
    const auto o1 = field(21, 1);
    const auto o0 = field(15, 1);
    const auto n = "x[" + str(806 + 2 * rn) + "]";
    const auto m = "x[" + str(806 + 2 * field(16, 5)) + "]";
    const auto addend = "x[" + str(806 + 2 * field(10, 5)) + "]";
    return assignVector("ulong2(fp_fused(" + addend + ", " + n + ", " + m + ", " +
                        ((o0 ^ o1) ? "true" : "false") + ", " + (o1 ? "true" : "false") + ", " +
                        str(format) + "u, x), 0ul)");
  }
  if ((bits & 0xff3e7c00) == 0x1e224000) {
    const int source = fpFormat(field(22, 2));
    const int target = fpFormat(field(15, 2));
    if (source < 0 || target < 0 || source == target)
      throw GuestError("Unsupported scalar FCVT precision");
    if (source <= 1 && target <= 1)
      return assignVector("ulong2(fp_convert_precision(x[" + str(806 + 2 * rn) +
                          "], " + (source == 0 ? "true" : "false") + ", x), 0ul)");
    return assignVector("ulong2(fp_convert(x[" + str(806 + 2 * rn) + "], " + str(source) +
                        "u, " + str(target) + "u, x), 0ul)");
  }
  if ((bits & 0xff3ffc00) == 0x1e214000) {
    const int format = fpFormat(field(22, 2));
    if (format < 0)
      throw GuestError("Unsupported scalar FNEG format");
    const auto source = "x[" + str(806 + 2 * rn) + "]";
    const auto value = format == 1
                           ? "(" + source + " ^ 0x8000000000000000ul)"
                           : format == 2 ? "ulong(ushort(" + source + ") ^ 0x8000u)"
                           : "ulong(uint(" + source + ") ^ 0x80000000u)";
    return assignVector("ulong2(" + value + ", 0ul)");
  }
  if ((bits & 0xfffffc00) == 0x9eae0000) { // FMOV Xd, Vn.D[1]
    return rd == 31 ? emit() : emit(reg(rd) + " = x[" +
        str(807 + 2 * rn) + "];");
  }
  if ((bits & 0xfffffc00) == 0x9eaf0000) { // FMOV Vd.D[1], Xn
    Strings code{"x[" + str(807 + 2 * rd) + "] = " + reg(rn) + ";",
        "if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) {",
        "for (uint lane = 0u; lane < 6u; ++lane) x[" +
            str(guestSMEZStart) + " + " +
            str(guestSMEZStride * rd) + "u + lane] = 0ul;",
        "}"};
    return emit(code[0], code[1], code[2], code[3]);
  }
  auto vectorMove = bits & 0xfffffc00;
  if (contains({0x1e260000, 0x1e270000, 0x9e660000, 0x9e670000, 0x1ee60000, 0x1ee70000,
                0x9ee60000, 0x9ee70000}, vectorMove)) {
    auto wide = field(31, 1) == 1;
    auto type = field(22, 2) == 3 ? (std::string("ushort"))
                : wide ? (std::string("ulong")) : (std::string("uint"));
    if (field(16, 1) == 0) {
      return emit(rd == 31 ? (std::string(""))
                           : (std::string(str(reg(rd))) + " = " + str(type) +
                              "(x[" + str(806 + 2 * rn) + "]);"));
    }
    return assignVector(
        (std::string("ulong2(") + str(type) + "(" + str(reg(rn)) + "), 0ul)"));
  }
  if ((bits & 0xbf3ffc00) == 0x0e31b800) {
    auto width = 8 << field(22, 2);
    if (!(width < 64 && (width != 32 || vectorBits == 128))) {
      throw GuestError((std::string("Invalid vector reduction arrangement")));
    }
    return assignVector((std::string("vector_sum(") + str(vector(rn)) + ", " +
                         str(width) + ", " + str(vectorBits) + ")"));
  }
  if ((bits & 0x9f3efc00) == 0x0e30a800) {
    auto width = 8 << field(22, 2);
    if (!(width < 64 && (width != 32 || vectorBits == 128))) {
      throw GuestError((std::string("Invalid vector min/max arrangement")));
    }
    auto minimum = field(16, 1) == 1;
    auto signedLanes = field(29, 1) == 0;
    return assignVector((std::string("vector_reduce_extreme_apply(") +
                         str(vector(rn)) + ", " + str(width) + ", " +
                         str(vectorBits) + ", " + str(minimum) + ", " +
                         str(signedLanes) + ")"));
  }
  const bool vectorEqualZero = (bits & 0xbf3ffc00) == 0x0e209800;
  const bool scalarEqualZero = (bits & 0xff3ffc00) == 0x5e209800;
  if (vectorEqualZero || scalarEqualZero) {
    const auto width = 8 << field(22, 2);
    if ((scalarEqualZero && width != 64) ||
        (vectorEqualZero && width == 64 && vectorBits != 128))
      throw GuestError("Invalid CMEQ zero arrangement");
    const auto count = scalarEqualZero ? 64 : vectorBits;
    return assignVector("vector_compare_equal_zero_apply(" + vector(rn) +
                        ", " + str(width) + ", " + str(count) + ")");
  }
  auto equalLanes = (bits & 0xbf20fc00) == 0x2e208c00;
  if (equalLanes || (bits & 0x9f20f400) == 0x0e203400) {
    auto width = 8 << field(22, 2);
    if (!(width != 64 || vectorBits == 128)) {
      throw GuestError((std::string("Invalid vector comparison arrangement")));
    }
    auto inclusive = field(11, 1) == 1;
    auto signedLanes = field(29, 1) == 0;
    return assignVector((std::string("vector_compare(") + str(vector(rn)) +
                         ", " + str(vector(field(16, 5))) + ", " + str(width) +
                         ", " + str(vectorBits) + ", " + str(inclusive) + ", " +
                         str(signedLanes) + ", " + str(equalLanes) + ")"));
  }
  if ((bits & 0xdf3ffc00) == 0x5e21d800) {
    const bool wide = field(22, 1) == 1;
    const bool unsignedValue = field(29, 1) == 1;
    const std::string raw = "x[" + str(806 + 2 * rn) + "]";
    const std::string source = wide ? raw
        : unsignedValue ? "ulong(uint(" + raw + "))" : "ulong(long(int(" + raw + ")))";
    const std::string negative = unsignedValue ? "false" : "(long(" + source + ") < 0)";
    return assignVector("ulong2(integer_to_float(" + source + ", " + negative + ", " +
                        str(wide ? 52 : 23) + "u, x), 0ul)");
  }
  {
    const auto select = bits & 0xbfe0fc00;
    if (select == 0x2e601c00 || select == 0x2ea01c00 || select == 0x2ee01c00) {
      const auto d = vector(rd);
      const auto n = vector(rn);
      const auto m = vector(field(16, 5));
      const std::string expression =
          select == 0x2e601c00 ? "((" + d + " & " + n + ") | (~" + d + " & " + m + "))"
          : select == 0x2ea01c00 ? "((" + d + " & ~" + m + ") | (" + n + " & " + m + "))"
                                 : "((" + d + " & " + m + ") | (" + n + " & ~" + m + "))";
      const auto mask = vectorBits == 128 ? "" : " & ulong2(~0ul, 0ul)";
      return assignVector("(" + expression + ")" + mask);
    }
  }
  auto vectorLogical = bits & 0xbfe0fc00;
  auto operation = Map<std::string>{{0x0e201c00, "&"},
                                    {0x0e601c00, "&"},
                                    {0x0ea01c00, "|"},
                                    {0x0ee01c00, "|"},
                                    {0x2e201c00, "^"}}[vectorLogical];
  if (operation) {
    auto right = vector(field(16, 5));
    auto inverted =
        contains({0x0e601c00, 0x0ee01c00}, vectorLogical) ? "~" : "";
    auto mask = vectorBits == 128 ? "" : " & ulong2(~0ul, 0ul)";
    return assignVector("(" + vector(rn) + " " + str(operation) + " " +
                        inverted + right + ")" + mask);
  }
  auto vectorOperation = bits & 0xbf20fc00;
  if (contains({0x2e204400, 0x0e001800, 0x0e208400, 0x1e208400, 0x2e208400,
                0x0e209400, 0x2e209400, 0x0e209c00},
               vectorOperation)) {
    auto width = 8 << field(22, 2);
    if (!(width < 64 || vectorBits == 128 || vectorOperation == 0x1e208400)) {
      throw GuestError((std::string("Invalid vector arrangement")));
    }
    auto arguments =
        (std::string(str(vector(rn))) + ", " + str(vector(field(16, 5))) +
         ", " + str(width) + ", " + str(vectorBits));
    if (vectorOperation == 0x0e208400 || vectorOperation == 0x1e208400 ||
        vectorOperation == 0x2e208400) {
      return assignVector(
          (std::string("vector_add(") + str(arguments) + ", " +
           str(vectorOperation == 0x2e208400 ? (std::string("true"))
                                             : (std::string("false"))) +
           ")"));
    }
    if (contains({0x0e209400, 0x2e209400, 0x0e209c00}, vectorOperation)) {
      if (!(width < 64)) {
        throw GuestError(
            (std::string("Invalid vector multiply-accumulate arrangement")));
      }
      auto accumulator = vectorOperation == 0x0e209c00
                             ? (std::string("ulong2(0)"))
                             : vector(rd);
      return assignVector(
          (std::string("vector_mla(") + str(accumulator) + ", " +
           str(arguments) + ", " +
           str(vectorOperation == 0x2e209400 ? (std::string("true"))
                                             : (std::string("false"))) +
           ")"));
    }
    auto helper = vectorOperation == 0x2e204400 ? (std::string("vector_ushl"))
                                                : (std::string("vector_uzp1"));
    return assignVector(
        (std::string(str(helper)) + "(" + str(arguments) + ")"));
  }
  auto immediateShift = bits & 0xbf80fc00;
  if ((contains({0x0f005400, 0x1f005400, 0x2f000400, 0x2f001400},
                immediateShift)) &&
      (field(16, 7) >= 8)) {
    auto encoded = int64_t(field(16, 7));
    auto width = 1 << (63 - __builtin_clzll(encoded));
    if (!(width < 64 || vectorBits == 128 || immediateShift == 0x1f005400)) {
      throw GuestError((std::string("Invalid vector shift arrangement")));
    }
    auto shift = immediateShift == 0x0f005400 || immediateShift == 0x1f005400
                     ? encoded - width
                     : 2 * width - encoded;
    auto accumulator =
        immediateShift == 0x2f001400 ? vector(rd) : (std::string("ulong2(0)"));
    return assignVector(
        (std::string("vector_shift(") + str(accumulator) + ", " +
         str(vector(rn)) + ", " + str(width) + ", " + str(vectorBits) + ", " +
         str(shift) + ", " +
         str(immediateShift == 0x0f005400 || immediateShift == 0x1f005400
                 ? (std::string("true"))
                 : (std::string("false"))) +
         ")"));
  }
  if ((bits & 0xbf800c00) == 0x2f000400) {
    auto mode = field(12, 4);
    if (contains({1, 3, 5, 7, 9, 11}, mode)) {
      auto width = mode < 8 ? 32 : 16;
      auto shift = int64_t((mode & 7) >> 1) * 8;
      auto immediate = (field(16, 3) << 5) | field(5, 5);
      auto mask = vectorBits == 128 ? (std::string("ulong2(~0ul)"))
                                    : (std::string("ulong2(~0ul, 0ul)"));
      return assignVector(
          (std::string("(") + str(vector(rd)) + " & ~vector_dup(" +
           str(uint64_t(immediate) << shift) + "ul, " + str(width) + ", " +
           str(vectorBits) + ")) & " + str(mask)));
    }
  }
  if ((bits & 0xbf800c00) == 0x2f000400) {
    auto mode = field(12, 4);
    if (contains({0, 2, 4, 6, 8, 10, 12, 13}, mode)) {
      auto width = mode < 8 || mode >= 12 ? 32 : 16;
      auto immediate = uint64_t((field(16, 3) << 5) | field(5, 5));
      uint64_t value;
      if (mode >= 12) {
        auto shift = mode == 12 ? 8 : 16;
        value = (immediate << shift) | ((uint64_t(1) << shift) - 1);
      } else {
        value = immediate << (int64_t((mode & 7) >> 1) * 8);
      }
      auto elementMask = width == 32 ? uint64_t(0xffffffff) : uint64_t(0xffff);
      return assignVector((std::string("vector_dup(") + str(~value & elementMask) +
                           "ul, " + str(width) + ", " + str(vectorBits) + ")"));
    }
  }
  if ((bits & 0xbf800c00) == 0x0f000400) {
    auto mode = field(12, 4);
    if (contains({12, 13}, mode)) {
      auto shift = mode == 12 ? 8 : 16;
      auto immediate = uint64_t((field(16, 3) << 5) | field(5, 5));
      auto value = (immediate << shift) | ((uint64_t(1) << shift) - 1);
      return assignVector((std::string("vector_dup(") + str(value) + "ul, 32, " +
                           str(vectorBits) + ")"));
    }
    if (contains({0, 2, 4, 6, 8, 10, 14}, mode)) {
      auto width = mode < 8 ? 32 : (mode == 14 ? 8 : 16);
      auto shift = mode == 14 ? 0 : int64_t((mode & 7) >> 1) * 8;
      auto immediate = uint64_t((field(16, 3) << 5) | field(5, 5)) << shift;
      return assignVector((std::string("vector_dup(") + str(immediate) +
                           "ul, " + str(width) + ", " + str(vectorBits) + ")"));
    }
  }
  if ((bits & 0xbff8fc00) == 0x2f00e400) {
    auto immediate = (field(16, 3) << 5) | field(5, 5);
    uint64_t value = 0;
    for (int byte = 0; byte < 8; ++byte)
      if ((immediate & (1 << byte)) != 0) {
        value |= uint64_t(255) << (byte * 8);
      }
    return assignVector((std::string("ulong2(") + str(value) + "ul, " +
                         str(vectorBits == 128 ? value : 0) + "ul)"));
  }
  // Each dispatch has one active guest thread. These operations are indivisible
  // at the scheduler boundary and shared buffers are synchronized on dispatch
  // completion.
  auto atomicOperation =
      Map<std::string>{{0x38200000, (std::string("+"))},
                       {0x38201000, (std::string("& ~"))},
                       {0x38202000, (std::string("^"))},
                       {0x38203000, (std::string("|"))},
                       {0x38204000, (std::string("smax"))},
                       {0x38205000, (std::string("smin"))},
                       {0x38206000, (std::string("umax"))},
                       {0x38207000, (std::string("umin"))}}[bits & 0x3f20fc00];
  auto atomicSwap = (bits & 0x3f20fc00) == 0x38208000;
  auto atomicCompare = (bits & 0x3fa07c00) == 0x08a07c00;
  if ((bits & 0xbfa07c00) == 0x08207c00) {
    auto compare = field(16, 5);
    if (!((compare % 2 == 0) && (rd % 2 == 0))) {
      throw GuestError((std::string("Invalid CASP regIndex pair")));
    }
    auto width = field(30, 1) == 0 ? 4 : 8;
    auto count = 2 * width;
    auto type = width == 4 ? (std::string("uint")) : (std::string("ulong"));
    auto pointer = physical((std::string("address")), count, false);
    auto secondResult =
        compare == 30 ? (std::string(""))
                      : (std::string(str(reg(compare + 1))) + " = oldHigh;");
    return emit((
        std::string("\n            { ulong address = ") + str(reg(rn, true)) +
        ";\n              if ((address & " + str(count - 1) + "ul) || " +
        str(outside((std::string("address")), count, false)) +
        ") {\n                  x[" + str(guestFaultAddress) +
        "] = address; x[34] = 2; return;\n              }\n              "
        "device uchar *pair = memory + " +
        str(pointer) +
        ";\n              ulong oldLow = load_guest_word(pair, " + str(width) +
        ");\n              ulong oldHigh = load_guest_word(pair + " +
        str(width) + ", " + str(width) + ");\n              if (oldLow == " +
        str(type) + "(" + str(reg(compare)) + ") && oldHigh == " + str(type) +
        "(" + str(reg(compare + 1)) +
        ")) {\n                  store_guest_word(pair, " + str(reg(rd)) +
        ", " + str(width) + ");\n                  store_guest_word(pair + " +
        str(width) + ", " + str(reg(rd + 1)) + ", " + str(width) +
        ");\n              }\n              " + str(reg(compare)) +
        " = oldLow;\n              " + str(secondResult) + " }\n            "));
  }
  auto ordered = (bits & 0x3fbffc00) == 0x089ffc00;
  auto rcpcAcquire = (bits & 0x3ffffc00) == 0x38bfc000;
  if ((bits & 0x3f200c00U) == 0x19000000U && decodedOperation) {
    const auto& operation = *decodedOperation;
    const auto bytes = operation.width / 8U;
    const bool load = operation.opcode != translate_core::Opcode::StoreUnscaledWriteback;
    const auto displacement = static_cast<std::int32_t>(operation.immediate);
    const auto wrappedOffset = static_cast<std::uint64_t>(
        static_cast<std::int64_t>(displacement));
    const auto address = reg(operation.source, true) + " + " +
                         str(wrappedOffset) + "ul";
    const auto pointer = physical((std::string("address")), bytes, load);
    Strings code{(std::string("{ ulong address = ") + address + ";"),
                 "if (rcpc2_alignment_fault(address, " + str(bytes) + ", " +
                     (load ? "false" : "true") + ", " + str(pc) +
                     "ul, x)) { x[32] = uint(z) | (uint(n) << 1) | (uint(v) << 2) | "
                     "(uint(c) << 3); return; }",
                 (std::string("if (") +
                  str(outside((std::string("address")), bytes, load)) +
                  ") { x[" + str(guestFaultAddress) + "] = address; x[33] = " +
                  str(pc) + "ul; x[32] = uint(z) | (uint(n) << 1) | "
                  "(uint(v) << 2) | (uint(c) << 3); x[34] = 2; return; }")};
    if (load) {
      code.push_back((std::string("ulong value = load_guest_word(memory + ") +
                      str(pointer) + ", " + str(bytes) + ");"));
      if (operation.opcode == translate_core::Opcode::LoadSignedScalar) {
        const bool targetIsX = (operation.shift & 4U) != 0U;
        const auto signedType = bytes == 1U ? "char" : bytes == 2U ? "short" : "int";
        const auto cast = targetIsX ? "long" : "uint";
        code.push_back((std::string("value = ulong(") + cast + "(" + signedType +
                        "(value)));"));
      } else if (bytes < 8U) {
        const auto unsignedType = bytes == 1U ? "uchar" : bytes == 2U ? "ushort" : "uint";
        code.push_back((std::string("value = ulong(") + unsignedType + "(value));"));
      }
      if (operation.destination != 31U) {
        code.push_back((std::string("x[") + str(operation.destination) +
                        "] = value;"));
      }
    } else {
      const auto sourceType = bytes == 1U ? "uchar" : bytes == 2U ? "ushort" :
                              bytes == 4U ? "uint" : "ulong";
      code.push_back((std::string("store_guest_word(memory + ") + str(pointer) +
                      ", " + sourceType + "(" + reg(operation.destination) +
                      "), " + str(bytes) + ");"));
    }
    code.push_back("}");
    auto instruction = make_instruction(code, {next});
    instruction.operation = operation;
    return instruction;
  }
  if (atomicOperation != nullptr || atomicSwap || atomicCompare || ordered ||
      rcpcAcquire) {
    auto width = 1 << field(30, 2);
    auto load = rcpcAcquire || (ordered && field(22, 1) == 1);
    auto address = reg(rn, true);
    auto source = reg(field(16, 5));
    auto mask = width == 8 ? UINT64_MAX : (uint64_t(1) << (width * 8)) - 1;
    auto pointer = physical((std::string("address")), width, load);
    const bool minMaxAtomic = atomicOperation &&
        (atomicOperation.value == "smax" || atomicOperation.value == "smin" ||
         atomicOperation.value == "umax" || atomicOperation.value == "umin");
    auto bound = minMaxAtomic
        ? (std::string("if (rcpc2_alignment_fault(address, ") + str(width) +
           "u, true, " + str(pc) + "ul, x)) return; if (" +
           str(outside((std::string("address")), width, true)) +
           ") { x[" + str(guestFaultAddress) + "] = address; x[33] = " +
           str(pc) + "ul; x[34] = 2; return; }")
        : (std::string("if ((address & ") + str(width - 1) + "ul) || " +
           str(outside((std::string("address")), width, load)) + ") { x[" +
           str(guestFaultAddress) + "] = address; x[33] = " + str(pc) +
           "ul; x[34] = 2; return; }");
    auto get = (std::string("ulong old = load_guest_word(memory + ") +
                str(pointer) + ", " + str(width) + ");");
    auto store = [&](std::string value) -> std::string {
      return (std::string("store_guest_word(memory + ") + str(pointer) + ", " +
              str(value) + ", " + str(width) + ");");
    };
    auto save = [&](uint32_t regIndex) -> std::string {
      return regIndex == 31 ? (std::string(""))
                            : (std::string(str(reg(regIndex))) + " = old;");
    };
    Strings operation;
    if (atomicOperation) {
      const auto operand = width == 1 ? (std::string("uchar(") + str(source) + ")")
          : width == 2 ? (std::string("ushort(") + str(source) + ")")
          : width == 4 ? (std::string("uint(") + str(source) + ")")
                       : str(source);
      if (atomicOperation.value == "umax") {
        operation = Strings{get,
                            store((std::string("old < ") + operand +
                                   " ? " + operand + " : old")),
                            save(rd)};
      } else if (atomicOperation.value == "umin") {
        operation = Strings{get,
                            store((std::string("old < ") + operand +
                                   " ? old : " + operand)),
                            save(rd)};
      } else if (atomicOperation.value == "smax" || atomicOperation.value == "smin") {
        const auto signedType = width == 1 ? std::string("char")
            : width == 2 ? std::string("short")
            : width == 4 ? std::string("int") : std::string("long");
        const auto signedOld = width == 4 ? "int(old)"
                                          : "long(" + signedType + "(old))";
        const auto signedOperand = width == 4
            ? "int(" + str(source) + ")"
            : "long(" + signedType + "(" + str(source) + "))";
        const auto chooseOld = atomicOperation.value == "smax"
            ? signedOld + " >= " + signedOperand
            : signedOld + " <= " + signedOperand;
        operation = Strings{get,
                            store((std::string("(") + chooseOld + ") ? old : " +
                                   operand)),
                            save(rd)};
      } else {
        operation = Strings{get,
                            store((std::string("old ") + str(atomicOperation) +
                                   " " + str(source))),
                            save(rd)};
      }
    } else if (atomicSwap) {
      operation = Strings{get, store(source), save(rd)};
    } else if (atomicCompare) {
      operation = Strings{get,
                          (std::string("if (old == (") + str(source) + " & " +
                           str(mask) + "ul)) { " + str(store(reg(rd))) + " }"),
                          save(field(16, 5))};
    } else if (load) {
      operation = Strings{get, save(rd)};
    } else {
      operation = Strings{store(reg(rd))};
    }
    auto instruction = make_instruction(
        Strings{(std::string("{ ulong address = ") + str(address) + ";"),
                bound} +
            operation + Strings{(std::string("}"))},
        PCs{next});
    if (decodedOperation && decodedOperation->opcode ==
                                translate_core::Opcode::LoadUnsignedMinMax) {
      instruction.operation = *decodedOperation;
    }
    return instruction;
  }
  auto registers =
      Map<int>{{0x7, 1}, {0xa, 2}, {0x6, 3}, {0x2, 4}}[field(12, 4)];
  if ((bits & 0xbf200000) == 0x0c000000 && registers) {
    auto post = field(23, 1) != 0;
    auto index = field(16, 5);
    if (!(post || index == 0)) {
      throw GuestError((std::string("Invalid SIMD structure address")));
    }
    auto width = field(30, 1) == 0 ? 8 : 16;
    auto bytes = registers * width;
    auto load = field(22, 1) != 0;
    auto base = reg(rn, true);
    auto pointer = physical((std::string("address")), bytes, load);
    auto code =
        Strings{(std::string("{ ulong address = ") + str(base) + ";"),
                (std::string("if (") +
                 str(outside((std::string("address")), bytes, load)) +
                 ") { x[33] = " + str(pc) + "ul; x[34] = 2; return; }")};
    for (int index = 0; index < registers; ++index) {
      auto slot = 806 + 2 * ((int64_t(rd) + index) & 31);
      auto start = (std::string("memory + ") + str(pointer) + " + " +
                    str(index * width));
      if (load) {
        code.push_back((std::string("x[") + str(slot) + "] = load_guest_word(" +
                        str(start) + ", 8);"));
        auto high =
            width == 16
                ? (std::string("load_guest_word(") + str(start) + " + 8, 8)")
                : (std::string("0"));
        code.push_back(
            (std::string("x[") + str(slot + 1) + "] = " + str(high) + ";"));
        code.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
            str(guestSMEZStart) + " + " +
            str(guestSMEZStride * ((rd + index) & 31u)) +
            "u + lane] = 0ul;");
      } else {
        code.push_back((std::string("store_guest_word(") + str(start) + ", x[" +
                        str(slot) + "], 8);"));
        if (width == 16) {
          code.push_back((std::string("store_guest_word(") + str(start) +
                          " + 8, x[" + str(slot + 1) + "], 8);"));
        }
      }
    }
    if (post) {
      code.push_back(
          (std::string(str(base)) + " += " +
           str(index == 31 ? (std::string(str(bytes)) + "ul") : reg(index)) +
           ";"));
    }
    return make_instruction(code + Strings{(std::string("}"))}, PCs{next});
  }
  auto vectorPair = bits & 0x3fc00000;
  // Mode (bits 24:23): 0 non-temporal (LDNP/STNP), 1 post-, 2 offset, 3 pre-index.
  if ((contains({0x2c000000, 0x2c400000, 0x2d000000, 0x2d400000, 0x2d800000,
                 0x2dc00000, 0x2c800000, 0x2cc00000},
                vectorPair)) &&
      (field(30, 2) < 3)) {
    auto width = 4 << field(30, 2);
    auto base = reg(rn, true);
    auto offset = sign_extend(field(15, 7), 7) * width;
    auto second = field(10, 5);
    auto mode = field(23, 2);
    auto load = field(22, 1) == 1;
    if (!(!load || rd != second)) {
      throw GuestError((std::string("Unpredictable vector pair overlap")));
    }
    auto address =
        mode == 1 ? base
                  : (std::string(str(base)) + " + ulong(" + str(offset) + ")");
    auto transfer = [&](uint32_t regIndex, int64_t displacement) -> Strings {
      auto first = 806 + 2 * regIndex;
      auto pointer = (std::string("memory + ") +
                      str(physical((std::string("address")), 2 * width, load)) +
                      " + " + str(displacement));
      auto count = std::min<int64_t>(8, width);
      if (load) {
        auto upper =
            width == 16
                ? (std::string("load_guest_word(") + str(pointer) + " + 8, 8)")
                : (std::string("0"));
        Strings result{
            (std::string("x[") + str(first) + "] = load_guest_word(" +
             str(pointer) + ", " + str(count) + ");"),
            (std::string("x[") + str(first + 1) + "] = " + str(upper) + ";")};
        result.push_back("if ((x[" + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
            str(guestSMEZStart) + " + " +
            str(guestSMEZStride * regIndex) +
            "u + lane] = 0ul;");
        return result;
      }
      auto lines = Strings{(std::string("store_guest_word(") + str(pointer) +
                            ", x[" + str(first) + "], " + str(count) + ");")};
      if (width == 16) {
        lines.push_back((std::string("store_guest_word(") + str(pointer) +
                         " + 8, x[" + str(first + 1) + "], 8);"));
      }
      return lines;
    };
    return make_instruction(
        Strings{(std::string("{ ulong address = ") + str(address) + ";"),
                (std::string("if (") +
                 str(outside((std::string("address")), 2 * width, load)) +
                 ") { x[33] = " + str(pc) + "ul; x[34] = 2; return; }")} +
            transfer(rd, 0) + transfer(second, width) +
            Strings{(mode == 0 || mode == 2) ? (std::string(""))
                              : (std::string(str(base)) + " += ulong(" +
                                 str(offset) + ");"),
                    (std::string("}"))},
        PCs{next});
  }
  auto indexedOffset = [&](int64_t width) -> std::string {
    auto source = reg(field(16, 5));
    std::string offset;
    switch (field(13, 3)) {
    case 2:
      offset = (std::string("ulong(uint(") + str(source) + "))");
      break;
    case 6:
      offset = (std::string("ulong(long(int(") + str(source) + ")))");
      break;
    default:
      offset = source;
      break;
    }
    auto scale = field(12, 1) == 1 ? ctz(width) : 0;
    return (std::string("(") + str(offset) + " << " + str(scale) + ")");
  };
  if (decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::LoadLiteral) {
    const auto kind = decodedOperation->shift;
    const auto bytes = kind == 1U ? 8U : 4U;
    const auto displacement = static_cast<std::int32_t>(decodedOperation->immediate);
    if ((displacement < 0 && pc < -static_cast<std::int64_t>(displacement)) ||
        (displacement > 0 && pc >
            std::numeric_limits<std::int64_t>::max() - displacement)) {
      throw GuestError("Invalid scalar literal load address");
    }
    const auto address = pc + displacement;
    if (address < 0 || static_cast<std::uint64_t>(address) >= guestCodeLimit ||
        bytes > guestCodeLimit - static_cast<std::uint64_t>(address)) {
      throw GuestError("Invalid scalar literal load address");
    }
    const auto logical = str(address) + "ul";
    const auto pointer = physical(logical, bytes, true);
    const auto loaded = "load_guest_word(memory + " + pointer + ", " +
                        str(bytes) + ")";
    const auto value = kind == 2U ? "ulong(long(int(" + loaded + ")))" : loaded;
    return emit("if (" + outside(logical, bytes, true) + ") { x[" +
                    str(guestFaultAddress) + "] = " + logical +
                    "; x[34] = 2; return; }",
                rd == 31 ? "" : reg(rd) + " = " + value + ";");
  }
  if (decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::LoadVectorMemory &&
      decodedOperation->shift == static_cast<std::uint32_t>(
          translate_core::VectorMemoryMode::Literal)) {
    const auto width = static_cast<std::int64_t>(decodedOperation->width / 8U);
    const auto displacement =
        static_cast<std::int32_t>(decodedOperation->immediate);
    const auto address = pc + displacement;
    if (!(width <= 16 && address >= 0)) {
      throw GuestError((std::string("Invalid SIMD literal load")));
    }
    auto logical = (std::string(str(address)) + "ul");
    auto pointer = physical(logical, width, true);
    auto upper = width == 16
                     ? (std::string("load_guest_word(memory + offset + 8, 8)"))
                     : (std::string("0ul"));
    auto slot = 806 + 2 * int64_t(decodedOperation->destination);
    return emit(
        (std::string("{ ulong offset = ") + str(pointer) + ";"),
        (std::string("if (") + str(outside(logical, width, true)) +
         ") { x[874] = " + logical + "; x[34] = 2; return; }"),
        (std::string("x[") + str(slot) +
         "] = load_guest_word(memory + offset, " +
         str(std::min<int64_t>(width, 8)) + ");"),
        (std::string("x[") + str(slot + 1) + "] = " + str(upper) + ";"),
        std::string("if ((x[") + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
         str(guestSMEZStart) + " + " +
         str(guestSMEZStride * decodedOperation->destination) +
         "u + lane] = 0ul; }");
  }
  const bool vectorLoad = decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::LoadVectorMemory;
  const bool vectorStore = decodedOperation &&
      decodedOperation->opcode == translate_core::Opcode::StoreVectorMemory;
  if ((vectorLoad || vectorStore) &&
      decodedOperation->shift != static_cast<std::uint32_t>(
          translate_core::VectorMemoryMode::Literal)) {
    const auto width = static_cast<std::int64_t>(decodedOperation->width / 8U);
    const auto mode = decodedOperation->shift & 7U;
    const auto displacement =
        static_cast<std::int32_t>(decodedOperation->immediate);
    const auto base = reg(decodedOperation->source, true);
    std::string offset;
    if (mode == static_cast<std::uint32_t>(
                    translate_core::VectorMemoryMode::RegisterOffset)) {
      const auto index = (decodedOperation->shift >> 3U) & 31U;
      const auto extension = (decodedOperation->shift >> 8U) & 7U;
      const auto scaled = (decodedOperation->shift >> 11U) & 1U;
      const auto source = reg(index);
      switch (extension) {
      case 2:
        offset = "ulong(uint(" + source + "))";
        break;
      case 6:
        offset = "ulong(long(int(" + source + ")))";
        break;
      default:
        offset = source;
        break;
      }
      if (scaled != 0U && width > 1) {
        offset = "(" + offset + " << " + str(ctz(width)) + ")";
      }
    } else {
      offset = "ulong(" + str(displacement) + ")";
    }
    const auto postIndex = mode == static_cast<std::uint32_t>(
                                      translate_core::VectorMemoryMode::PostIndex);
    const auto writeback = postIndex || mode == static_cast<std::uint32_t>(
                                            translate_core::VectorMemoryMode::PreIndex);
    const auto address = postIndex
        ? base : (std::string(str(base)) + " + " + str(offset));
    const auto slot = 806 + 2 * int64_t(decodedOperation->destination);
    const auto count = std::min<std::int64_t>(width, 8);
    const auto pointer = physical("address", width, vectorLoad);
    const auto upper = width == 16
        ? (std::string("load_guest_word(memory + ") + str(pointer) + " + 8, 8)")
        : std::string("0ul");
    const auto transfer = vectorLoad
        ? (std::string("x[") + str(slot) + "] = load_guest_word(memory + " +
           str(pointer) + ", " + str(count) + "); x[" + str(slot + 1) +
           "] = " + str(upper) + ";")
        : (std::string("store_guest_word(memory + ") + str(pointer) + ", x[" +
           str(slot) + "], " + str(count) + ");") +
              (width == 16
                   ? (std::string(" store_guest_word(memory + ") + str(pointer) +
                      " + 8, x[" + str(slot + 1) + "], 8);")
                   : std::string{});
    return emit((std::string("{ ulong address = ") + str(address) + ";"),
                (std::string("if (") +
                 str(outside("address", width, vectorLoad)) +
                 ") { x[874] = address; x[34] = 2; return; }"),
                transfer,
                vectorLoad ? std::string("if ((x[") + str(guestSMESVCR) + "] & 1ul) != 0ul) for (uint lane = 0u; lane < 6u; ++lane) x[" +
                    str(guestSMEZStart) + " + " +
                    str(guestSMEZStride * decodedOperation->destination) +
                    "u + lane] = 0ul;" : std::string{},
                writeback ? (std::string(str(base)) + " += ulong(" +
                                  str(displacement) + ");")
                          : std::string{},
                std::string("}"));
  }
  if (((bits & 0x3f000000) == 0x3d000000 || ((bits & 0x3f200000) == 0x3c000000 &&
                                              field(10, 2) != 2)) &&
      field(30, 2) <= 1 && field(23, 1) == 0) {
    // LDR/STR/LDUR/STUR of B and H registers (scaled, unscaled, pre/post-index).
    const bool scaled = (bits & 0x3f000000) == 0x3d000000;
    const auto width = int64_t(1) << field(30, 2);
    const bool load = field(22, 1) == 1;
    const auto mode = scaled ? 0u : field(10, 2);
    const int64_t displacement = scaled ? int64_t(field(10, 12)) * width
                                        : sign_extend(field(12, 9), 9);
    const auto base = reg(rn, true);
    const auto address = mode == 1 ? std::string(base)
        : "(" + std::string(base) + " + ulong(" + str(displacement) + "))";
    const auto slot = 806 + 2 * int64_t(rd);
    const auto pointer = physical("address", width, load);
    const auto transfer = load
        ? "x[" + str(slot) + "] = load_guest_word(memory + " + pointer + ", " + str(width) +
              "); x[" + str(slot + 1) + "] = 0ul;"
        : "store_guest_word(memory + " + pointer + ", x[" + str(slot) + "], " + str(width) + ");";
    return emit("{ ulong address = " + address + ";",
                "if (" + outside("address", width, load) + ") { x[874] = address; x[34] = 2; return; }",
                transfer,
                (mode == 1 || mode == 3) ? std::string(base) + " += ulong(" + str(displacement) + ");"
                                         : std::string{},
                "}");
  }
  auto pair = bits & 0xffc00000;
  auto pairEncoding = pair & 0x7fffffff;
  const bool signedPair = contains({0x69400000, 0x69c00000, 0x68c00000}, pair);
  if (signedPair || (contains({0x28000000, 0x28400000, 0x29000000, 0x29400000,
                               0x29800000, 0x29c00000, 0x28800000, 0x28c00000},
                              pairEncoding) &&
                     field(30, 1) == 0)) {
    auto wide = field(31, 1) == 1;
    auto width = wide ? 8 : 4;
    auto type = wide ? (std::string("ulong")) : (std::string("uint"));
    auto base = reg(rn, true);
    auto second = field(10, 5);
    auto load = field(22, 1) == 1;
    auto mode = field(23, 2);
    if (!((!load || rd != second) &&
          (rn == 31 || mode == 0 || mode == 2 || (rn != rd && rn != second)))) {
      throw GuestError((std::string("Unpredictable pair register overlap")));
    }
    auto offset = sign_extend(field(15, 7), 7) * width;
    auto address =
        mode == 1
            ? base
            : (std::string("(") + str(base) + " + ulong(" + str(offset) + "))");
    auto bounds =
        (std::string("if (") +
         str(outside((std::string("address")), 2 * width, load)) + ") { x[" +
         str(guestFaultAddress) + "] = address; x[34] = 2; return; }");
    auto transfer = [&](uint32_t regIndex, int64_t offset) -> std::string {
      auto pointer = (std::string("memory + ") +
                      str(physical((std::string("address")), 2 * width, load)) +
                      " + " + str(offset));
      if (load) {
        const std::string value =
            "load_guest_word(" + pointer + ", " + str(width) + ")";
        return regIndex == 31
                   ? ""
                   : reg(regIndex) + " = " +
                         (signedPair ? "ulong(long(int(" + value + ")))"
                                     : value) +
                         ";";
      }
      return (std::string("store_guest_word(") + str(pointer) + ", " +
              str(type) + "(" + str(reg(regIndex)) + "), " + str(width) + ");");
    };
    auto firstAccess = transfer(rd, 0);
    auto secondAccess = transfer(second, width);
    return emit((std::string("{ ulong address = ") + str(address) + ";"),
                bounds, firstAccess, secondAccess,
                (mode == 0 || mode == 2) ? (std::string(""))
                          : (std::string(str(base)) + " += ulong(" +
                             str(offset) + ");"),
                (std::string("}")));
  }
  auto indexed = bits & 0xffe00c00;
  auto indexedWidths = Map<int>{
      {0x38600800, 1}, {0x78600800, 2}, {0xb8600800, 4}, {0xf8600800, 8},
      {0x38200800, 1}, {0x78200800, 2}, {0xb8200800, 4}, {0xf8200800, 8},
      {0x38a00800, 1}, {0x38e00800, 1}, {0x78a00800, 2}, {0x78e00800, 2},
      {0xb8a00800, 4}};
  if (auto width = indexedWidths[indexed];
      width && contains({2, 3, 6, 7}, field(13, 3))) {
    auto signExtend = field(23, 1) == 1;
    auto load = signExtend || field(22, 1) == 1;
    auto address = (std::string("(") + str(reg(rn, true)) + " + " +
                    str(indexedOffset(width)) + ")");
    auto pointer = physical(address, width, load);
    auto value = (std::string("load_guest_word(memory + ") + str(pointer) +
                  ", " + str(width) + ")");
    auto signedType = width == 1 ? (std::string("char"))
                                 : (width == 2 ? (std::string("short"))
                                               : (std::string("int")));
    auto destination = field(22, 1) == 1 ? (std::string("uint(int"))
                                         : (std::string("ulong(long"));
    auto result = signExtend ? (std::string(str(destination)) + "(" +
                                str(signedType) + "(" + str(value) + ")))")
                             : value;
    auto operation =
        load ? (rd == 31
                    ? (std::string(""))
                    : (std::string(str(reg(rd))) + " = " + str(result) + ";"))
             : (std::string("store_guest_word(memory + ") + str(pointer) +
                ", " + str(reg(rd)) + ", " + str(width) + ");");
    return emit((std::string("if (") + str(outside(address, width, load)) +
                 ") { x[" + str(guestFaultAddress) + "] = " + str(address) +
                 "; x[34] = 2; return; }"),
                operation);
  }
  auto unsignedValue = bits & 0xffc00000;
  auto post = bits & 0xffe00c00;
  auto loads = Map<int>{
      {0x39400000, 1}, {0x79400000, 2}, {0xb9400000, 4}, {0xf9400000, 8}};
  auto stores = Map<int>{
      {0x39000000, 1}, {0x79000000, 2}, {0xb9000000, 4}, {0xf9000000, 8}};
  auto postLoads = Map<int>{{0x38400400, 1}, {0x38400c00, 1}, {0x78400400, 2},
                            {0x78400c00, 2}, {0xb8400400, 4}, {0xb8400c00, 4},
                            {0xf8400400, 8}, {0xf8400c00, 8}};
  auto postStores = Map<int>{{0x38000400, 1}, {0x38000c00, 1}, {0x78000400, 2},
                             {0x78000c00, 2}, {0xb8000400, 4}, {0xb8000c00, 4},
                             {0xf8000400, 8}, {0xf8000c00, 8}};
  auto unscaledLoads = Map<int>{
      {0x38400000, 1}, {0x78400000, 2}, {0xb8400000, 4}, {0xf8400000, 8}};
  auto unscaledStores = Map<int>{
      {0x38000000, 1}, {0x78000000, 2}, {0xb8000000, 4}, {0xf8000000, 8}};
  auto signedLoads = Map<int>{{0x39800000, 1},
                              {0x39c00000, 1},
                              {0x79800000, 2},
                              {0x79c00000, 2},
                              {0xb9800000, 4}};
  auto signedIndexed =
      field(24, 1) == 0 && field(21, 1) == 0 && field(10, 2) != 2
          ? signedLoads[unsignedValue | 0x01000000]
          : nullptr;
  auto signedWidth = first(signedLoads[unsignedValue], signedIndexed);
  if (auto width =
          first(signedWidth, loads[unsignedValue], stores[unsignedValue],
                postLoads[post], postStores[post], unscaledLoads[post],
                unscaledStores[post])) {
    auto load = signedWidth != nullptr || loads[unsignedValue] != nullptr ||
                postLoads[post] != nullptr || unscaledLoads[post] != nullptr;
    auto update = (signedIndexed != nullptr && field(10, 2) != 0) ||
                  postLoads[post] != nullptr || postStores[post] != nullptr;
    auto unscaled = signedIndexed != nullptr ||
                    unscaledLoads[post] != nullptr ||
                    unscaledStores[post] != nullptr;
    if (!(!update || rn == 31 || rn != rd)) {
      throw GuestError(
          (std::string("Unpredictable load/store register overlap")));
    }
    auto base = reg(rn, true);
    auto displacement = sign_extend(field(12, 9), 9);
    auto address =
        update ? (field(11, 1) == 1 ? (std::string("(") + str(base) +
                                       " + ulong(" + str(displacement) + "))")
                                    : base)
               : (unscaled ? (std::string("(") + str(base) + " + ulong(" +
                              str(displacement) + "))")
                           : (std::string("(") + str(base) + " + " +
                              str(field(10, 12) * width) + "ul)"));
    auto pointer = physical(address, int64_t(width), load);
    auto access = (std::string("load_guest_word(memory + ") + str(pointer) +
                   ", " + str(width) + ")");
    auto loaded = access;
    if (signedWidth != nullptr) {
      auto type = width == 1 ? (std::string("char"))
                             : (width == 2 ? (std::string("short"))
                                           : (std::string("int")));
      loaded = field(22, 1) == 1 ? (std::string("uint(int(") + str(type) + "(" +
                                    str(access) + ")))")
                                 : (std::string("ulong(long(") + str(type) +
                                    "(" + str(access) + ")))");
    }
    auto operation =
        load ? (rd == 31
                    ? (std::string(""))
                    : (std::string(str(reg(rd))) + " = " + str(loaded) + ";"))
             : (std::string("store_guest_word(memory + ") + str(pointer) +
                ", " + str(reg(rd)) + ", " + str(width) + ");");
    return emit((std::string("if (") +
                 str(outside(address, int64_t(width), load)) + ") { x[" +
                 str(guestFaultAddress) + "] = " + str(address) +
                 "; x[34] = 2; return; }"),
                operation,
                update ? (std::string(str(base)) + " += ulong(" +
                          str(sign_extend(field(12, 9), 9)) + ");")
                       : (std::string("")));
  }
  // LDRAA/LDRAB: authenticate Xn with DA/DB and a zero modifier, then load
  // 64 bits at the authenticated address plus the scaled S:imm9 offset.
  if ((bits & 0xff200400) == 0xf8200400) {
    const auto key = 2 + field(23, 1);
    const auto offset = sign_extend((field(22, 1) << 9) | field(12, 9), 10) * 8;
    const bool writeback = field(11, 1) == 1;
    if (writeback && rn == rd && rn != 31) {
      throw GuestError("Unpredictable LDRAA/LDRAB writeback overlap");
    }
    const auto base = reg(rn, true);
    return emit("{ ulong authenticated = authenticate_guest_pointer(x, " + base + ", 0ul, " +
                    str(key) + "ul);",
                "if (authenticated == ~0ul) { x[" + str(guestFaultAddress) + "] = " + base +
                    "; x[" + str(guestCacheFaultAddress) + "] = 0ul; x[33] = " + str(pc) +
                    "ul; x[34] = 9; return; }",
                "ulong address = authenticated + ulong(" + str(offset) + ");",
                "if (" + outside("address", 8, true) + ") { x[" + str(guestFaultAddress) +
                    "] = address; x[34] = 2; return; }",
                "ulong value = load_guest_word(memory + " + physical("address", 8, true) +
                    ", 8);",
                writeback ? base + " = address;" : std::string(),
                rd == 31 ? std::string() : reg(rd) + " = value;", "}");
  }
  if (auto lowered = vector_ops::lower(bits, pc, cached)) {
    return *lowered;
  }
  return translate_core::decode(bits, pc, (std::string("ul")));
}
} // namespace arm64metal
