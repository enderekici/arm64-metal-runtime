# macOS drop-in compatibility contract

**Scope:** Broad, unmodified macOS compatibility remains the target. This matrix covers measured ARM64 Darwin contracts for executables launched by `arm64-metal` on Apple Silicon; it does not claim general macOS compatibility. A green fixture proves only its artifact, inputs, flags, runtime, and host envelope. There is no aggregate compatibility percentage.

## 2026-12-02 headless qualification

The stack and I8MM package was built from `37ca37d597f02be360ec7d3961a46d484bf84295`.
Archive SHA-256 `e61c320c76b6e97dccb5d6e0ec7805a2fb424963eabec9c2b3446503e152108b`,
launcher SHA-256 `077b2fc57726b306d2697c3356325448ac50d73bef95182d1445c107a7da3412`.
Its receipts and archive are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/stack-release/`.

- Main-stack pages are aligned and protectable. Bootstrap arguments, environment,
  thread-local storage and scratch data have their own range. Native and Metal
  matched for denied accesses, preservation of unread pipe bytes, and read/write
  restoration. Root `make verify` and the guard fixture passed on the archive.
  The original three-page probe also passed with the same shared-cache and AOT
  settings as JNI. JNI reached cached `pthread_setname_np` and stopped during
  authentication of its synthetic pthread structure. The guest process exited 1.
  `java -version` reached its 1,500-second limit without printing a version.
- I8MM `USDOT` and `SUDOT` vector and indexed forms matched native in translated
  mode and in interpreter mode through its translated fallback.
- The 29 unchanged CLI checks and gzip/bzip2 compression comparison passed.
  The component run passed 31 of 32 cases. The optimized host build exposed a
  `kevent_qos` bridge failure. The host variadic `syscall` stub forwards seven
  arguments, while `kevent_qos` needs eight. Calling the typed host wrapper made
  the same two-event fixture pass on the isolated corrected optimized build.

The default C++ build enables `-O2` and preserves caller-supplied `CXXFLAGS`.
An A/B before the stack changes cut the median `update_words` warm JSON batch
round trip at 16,384 invocations from 1.81 s to 0.66 s with identical results.
Metal System Trace measured 167 microseconds of GPU execution at that size.
On 1 MiB `cksum`, both interpreter-enabled and translated runs instead spent
about 11 seconds in the GPU. These two workloads expose different costs.
The low-I/O synthetic hash batch found a crossover on the optimized build.
Its scope, CPU worker counts and timing boundaries are recorded under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/perf/`.

The follow-up archive from `d01d741d2210922367f7327801b9ac362578a3b5`
contains the typed `kevent_qos` bridge, guest-local pthread names, and
BF16 vector narrowing. Its archive SHA-256 is
`7578d57b8b96c27ef8b624f1d6e422cd39d3fdf70a6e74d966ca375157a85f9f`.
The launcher SHA-256 is
`dbebda77b974fa042bfc3f66c9dde01982e5e580d33a8b3b8275dbe06eedeb2b`.
The archive passed the 42 launch and 2,048 function comparisons, interpreter
and demand-cache suites, all 32 component cases, guard and thread-name
regressions, 29 CLI checks, and compression. The BF16 differential matched
native output and sticky FP flags, including the existing FP16 control. The
separate BF16 helper is included only in shaders that call it, keeping ordinary
NEON shader text unchanged. FP trap enables and FIZ behavior outside this
conversion remain outside the qualified scope.

JNI advanced through pthread naming, worker creation and VM initialization,
then reached its 1,250-second limit while still making progress. The separate
`java -version` run exited 1 at `___chkstk_darwin` after creating a launcher
thread with a zero guard size. The host stack-probe callback only looked up
workers with a guard mapping, so that worker's stack lower bound was absent.

The package also matched native in 100 synthetic hash-batch comparisons over
five batch sizes and four CPU worker counts. At 16,384 invocations, the median
Metal round trip was 67 ms and the 14-worker native round trip was 94 ms.
These runs overlapped startup and regression work. Receipts for the archive,
checks and timings are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/name-release/`.

The archive built from `79ba917f276eb548a4281cca631e0322d8496f18` fixes the
guardless worker stack lower bound. A worker with a guard still uses its guard
end. The same two-worker fixture failed at host service 32 on the preceding
archive and matched native in translated and interpreter modes on this archive.
The launch, function, main-stack, pthread-name, 32 component, interpreter,
demand-cache, I8MM, and 29 unchanged CLI comparisons passed, including the
compression cases. The CLI rerun used the shared verification command runner
after the previous shell watchdog stalled following a completed command.
The Java gate preserved the native workload result and detected an
intentionally short guest timeout with the new runner.

The archive SHA-256 is
`418e667adcbd0e4cd87f72bdb1a106c3ad79de410b6a1ec0ce7c27aee94da939`.
The launcher SHA-256 is
`19084cd8bcd03f4e8bb0d198415ff6b42c7195aa23bd20092537e33406a2df83`.
Its archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/chkstk-release/`.

Both Azul launcher runs on that archive advanced past the stack probe, then
HotSpot reported a fatal `mprotect` failure for 49,152 bytes at the bottom of
the zero-guard JLI worker stack. The runs were stopped after the fatal error
appeared in the guest output. Default version and C2 receipts are in the
`version/` and `c2/` subdirectories.

The package built from `3d8e6d5627b7c89c4b0e4b521958328e4ad33a09` tracks
page protection throughout runtime-owned pthread stack storage. It removes
the protection overlays when the thread is reaped. The new component case
matches native for 48 KiB protection, denied pipe reads and writes, data
restoration, and a subsequent worker after reap. The original package failed
all four worker checks. Both GPU modes passed, with trace evidence that
the guest reused the same stack addresses on the subsequent workers.
The package passed 42 launch comparisons, 2,048 function comparisons, all
33 component cases, and the interpreter, demand-cache, I8MM, unchanged
CLI, and compression gates.

Archive SHA-256 `289b2f87224a5086842133db68a00ee0ad8f7b587c4b598971f4ce0f75202851`.
Launcher SHA-256 `8dae0ff6bb60a89e5ab21c9bc0c46cbd5a23c78508363344c77be59932091314`.
The package and its receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/worker-protect-release/`.

The older direct JNI run with Serial GC and `-Xint` reached HotSpot
Metaspace after 2,082 seconds and 1,695,085 dispatches. It exited 1 during
`bzero` at `Metaspace::allocate+132`. The 1,144-byte destination crossed
`0x7200050000`. It did not reach the JNI result marker. The frozen input
and receipts are in `name-release/serial-jni/`.

The archive built from `f5a5da42e84a92f59b106cd775b4c2599cbb7804` fills
adjacent guest pages with separate backing allocations. The original package
failed the focused 1,144-byte `bzero` call. The replacement matched native
for both `bzero` and `memset`, including bytes outside the fill. It passed
42 launch and 2,048 function comparisons, all 34 component cases, interpreter
and demand-cache verification, 29 unchanged CLI checks, and compression.
The archive SHA-256 is
`abad67e28a5c0e2fe9b6ee31ad5ba9d20269e6c81d3d270f08c1b615bc0d8499`.
The archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/split-fill-release/`.

The archive built from `ac409f2c59669cdd3442335cddcfa08d6a836e33` supports
readable and writable private file views through guest VM mappings. The
fixture compares fixed and nonfixed views, a permission change, preservation
after an invalid offset, and private writes that leave the file unchanged.
The previous split-fill archive failed on the first fixed file view.
All 35 component cases and the launch, function, interpreter, demand-cache,
CLI and compression gates passed. The private bytes are copied into guest
backing when the view is created.

Archive SHA-256 `ced75bc79a8a2f219ac16e929626434b82893782e86595da0068d6b58db2a250`.
The archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/private-vm-release/`.

An earlier fixed-view package reached both core mappings of Azul's shared
class archive and stopped at the writable nonfixed bitmap mapping.
The private-VM package mapped all three static regions, loaded the archived
heap, and enabled the full module graph. It subsequently reached HotSpot's
`Field too big for insn` assertion. The split-fill JNI replay had reached the
same assertion after archive fallback. The JNI result marker is still open.

The package from `6d2e074354c9bb29dc230c1d5e6c2ef01a363bff` routes a
translated plain return to a direct-call continuation already compiled into
the same shader. The return first checks authentication and special targets.
On a 1,024-call ARM64e fixture, native and both packages returned the same
result. The frozen candidate cut dispatches from 1,026 to 2 and warm median
runtime wall time from 319 ms to 189 ms over three samples per launcher.
Other runtime probes were active. A separate indirect-call fixture
retained its 130 dispatches and native result. The return-sentinel control
returned 42. All 35 component cases and the launch, function, interpreter,
demand-cache, CLI and compression gates passed on the frozen candidate.

Archive SHA-256 `54744b93c9cf35ac89c2e19826811e3ec40b8a74364fdddd9cc91a0e4e6884ff`.
The archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/translated-return-release/`.

The direct JNI diagnostic stopped at HotSpot's original error entry with
`MacroAssembler::zero_dcache_blocks+0x450` as its return PC. The block length
loaded by that function was zero. The earlier launcher set the prohibition bit
in `DCZID_EL0`. Native M4 reports `0x4`, which describes a 64-byte block.

The package from `22420ae` reports the host register value and implements
`DC ZVA` in translated kernels. The native comparison zeroes the aligned
64-byte block containing an unaligned address and checks the surrounding
blocks. With demand caching enabled, a resident read-only page produces the
same SIGBUS as native. The guest interpreter can route the instruction
through translated execution. All 37 component cases and the launch,
function, interpreter, demand-cache, CLI, and compression gates passed.

Archive SHA-256 `6d91f4f0c79466f06d891dff2cac1cd839022c1d7357fbeb57e7d53128bcfbab`.
The archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/dczva-protection-release/`.

After DC ZVA, Azul mapped its shared classes and heap, finished generating
and dispatching executable stubs, then stopped on a one-byte read from an
unmapped address. The native control delivered SIGSEGV with `SEGV_ACCERR`
at that address and preserved the read's destination register when its
handler advanced the PC. The previous launcher exited before delivering a
signal. The archive from `6ca904747ed0a35eff34f05bd6e878cf6b578473`
matches that native control with demand cache enabled in both launch modes.
The 180-second translated run with all cached initializers timed out during
startup. Its focused run with demand cache and no cached initializers passed.

The archive passed all 38 selected component cases, 42 launch comparisons,
2,048 function comparisons, the interpreter and demand-cache gates, 29
unchanged CLI checks, and compression. Archive SHA-256 is
`1e085539d8ed01eeb2da1be85ba65d43ddf1a465d1039de556c72618554102c4`.
JNI and C2 acceptance still require the workload result markers. The C2
checker now matches the dispatch against every code range reported for the
target method and rejects addresses reported for another method. The archive
and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/unmapped-demand-release/`.

The archive from `8f8d2b4044371a53224d3b83c205eac88af00592` writes SP for
non-flag-setting logical immediate operations. HotSpot's call stub uses
`AND SP` to reserve room below its Java arguments. Previously both GPU
backends discarded that write, and the callee's frame prologue saved the
return address over the first argument. The native fixture and both fixed
GPU backends exited 42. Both previous backends exited 11 after detecting
the overwritten argument. The fixture also checks ORR, WSP EOR and TST.

All 39 selected component cases, 42 launch comparisons, 2,048 function
comparisons, interpreter, demand-cache, 29 unchanged CLI and compression
gates passed. Archive SHA-256 is
`2683e0f42c0addf2c370e26f84775677b4979cb10f71ea9ce48df81ae8aa5ae2`.
Azul JNI progressed from the corrupted receiver to Darwin syscall 381
after more than 1.67 million GPU dispatches. The JNI result marker is
pending. The archive and receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/logical-sp-release/`.

The archive from `06d0553f6ec63e083612f30303d3c530b491301b` handles the
guest's self query for a sandbox container path. The installed macOS wrapper
uses `Sandbox` call 4. Native returned `ENOTSUP` and preserved the output
buffer, and both GPU launch modes matched. The existing sandbox persona and
AMFI refusal checks passed. A native backtrace placed this query in Java's
system-properties initialization through `confstr`.

This archive passed the 42 launch and 2,048 function comparisons, all 40
component cases across the first run and unchanged retries, the interpreter
and demand-cache gates, 29 unchanged CLI checks, and compression. Three
component cases initially timed out and each passed its original deadline
on retry. The archive SHA-256 is
`fcf54409ae11a84c5504f81f1b8c86c4f128d94207036fcb594e4e0e41cc0e78`.
Receipts are under
`/Users/ender/code/evamcep/arm64-metal-work/logs/headless-20261202/sandbox-container-release/`.

The DC ZVA archive also passed a synthetic batch replay with all four
qualification GPU slots held by the benchmark. The median of five timed
rounds at 4,096 invocations was 22.039 ms on Metal and 31.948 ms on the
fastest tested native CPU configuration, which used four workers. At
16,384 invocations it was 77.563 ms on Metal and 83.520 ms using 14 native
workers. Each invocation ran 8,192 rounds and every result matched.
The host remained under load. See `dczva-protection-release/isolated-batch.json`
for the timing samples and CPU configurations.

HotSpot startup filled the default JIT trace before the workload ran.
The Java gate now requests a 16,384-event budget. The owned MAP_JIT rewrite
fixture matched native results and emitted two mapping generations with the
default and expanded budgets, one event and one limit message at a budget
of one, and no events with tracing disabled. The archive passed the launch,
function and stack checks. Its SHA-256 is
`64b1f8e2da93429fa28caebacfbddadfe9d915d1e544f77f139a19ba74d486dc`.
The archive and receipts are under `jit-trace-budget-release/`.

The archive from `c5ffbb6182b9c5582de7483b90621ebfecfc768d` handles
`printf` string precision and bounds guest-memory reads to the requested byte
count. The previous Azul JNI and C2 JNI profiles reached the installed
`libsystem_coreservices` call whose format is `%s%.*s/%s/%s`. The previous
archive rejected the conversion. The native oracle and both GPU launch modes
matched for this format, width, truncation, and strings bordering a protected
page. All 41 selected component cases, 42 launch and 2,048 function
comparisons, the interpreter and formatter tests, the 29 unchanged CLI checks,
and compression passed. Archive SHA-256 is
`141ad1e50306ea31d39e625dd5eb382b5a083e56de7fddd74ad06d5542145ed4`.
Receipts and JVM replays are under `string-precision-release/`.

The archive from `e0cfedf5add9bd1d550c382057af232a93e60dc2` authenticates
signed dyld add-image callbacks before registering and dispatching them.
Both Azul JNI profiles passed the formatter and stopped on a signed callback
from `libsystem_trace`. The native and both GPU launch modes then matched
for a signed add-image registration, and a wrong modifier was rejected
before notification. The local and reentrant unsigned add-image controls
also passed.

The archive passed all 42 selected component cases, 42 launch and 2,048
function comparisons, the interpreter and demand-cache gates, 29 unchanged
CLI checks, and compression. Archive SHA-256 is
`07f024e8f2603b29113098eb321ce0995b3ae186458cb748c079ed1561f43506`.
Receipts and JVM replays are under `dyld-callback-auth-release/`.

## 2026-12-02 checkpoint

The package was built from `8e4f92993c27c4fbb169409fd9cbb037c95426c6` on Apple M4 Pro, macOS
27.2.1 (26B131). Archive SHA-256 `03d8f4bee1082c4dfbbfd7ccc2520045a52987cc1dd81dc359717e78670c6dc1`, launcher
`d62603b19713a63413520869454c955bd109dccc2f8cfabf706eeb8e1c893528`, and interpreter metallib `6e55ffe01113631702ebb4eda7dff226ab012d9d66d2d5a4073c866c404b3873`. Receipts and the
archive are in `/Users/ender/code/evamcep/arm64-metal-work/logs/resume-20261202/release/`.

- Scalar REV32 and both REV16 widths passed in translated and AOT execution.
  The baseline rejected the legal REV32 fixture.
- The Darwin link-register PAC, AUT, and XPACLRI hint fixtures passed in
  ARM64 and ARM64e processes. They check the launch architecture's signing
  behavior against native. PAC remains software modeled.
- Horizontal and vertical SME MOVA writes to ZA passed at S width, including
  masked merge and slice wraparound at the modeled 512-bit SVL.
- Standard BF16 BFMMLA matched native for all four output lanes and default
  NaN. BFDOT also matched after sharing the accumulation code. FEAT_EBF16 is
  outside the tested model.

`make verify` passed with 42 launch and 2,048 function comparisons. The
interpreter, demand-cache, SME, and all 29 component cases passed. The
unchanged CLI runner passed 29 checks, including tee filesystem effects.
Gzip and bzip2 decoding and malformed gzip passed. `tar` listing and
extraction matched native, including file types, modes, and contents.
Warm-cache `plutil` matched native for valid and malformed linting and
binary conversion. The cold `plutil` run reached its 1,500-second budget.
The Azul 26.0.1 JNI entry check matched native for `dlopen`, default JVM
arguments and the initial VM count.

The refreshed Arm inventory covers 4,429 records and 8,762 sampled words. It
records 13 newly decoded words and no lost decoded samples. Legal native
execution probes establish behavior for the cases above. Broad ISA coverage
and general macOS compatibility remain open.

### Darwin JVM startup follow-up

The dyld UUID fixture matches native on the main image and a cached
image, including failure cases for absent UUIDs and invalid headers.
The Azul 26.0.1 `libjvm` and `libjimage` load fixture matches native.
A separate fixture checks `LC_ID_DYLIB` resolution for a unique already
loaded `@rpath` dependency. The signal fixture installs and handles six
SIGTRAP deliveries with `SA_ONSTACK` and no configured alternate stack.
The memory fixture checks the safepoint reservation pattern, including
fixed commit, zeroed recommit and preservation of neighboring pages.

The follow-up private condition-variable fixture matches native for
`pthread_cond_init` with explicit default attributes, signal and destroy.
The preceding build returned `Guest condition attributes unsupported`.
Process-shared condition variables and a configured alternate signal
stack still require implementation.

The follow-up package was built from `9e7a836dcf52098dddc32345e0c7cf0c5ed949e6`.
The archive SHA-256 is `69de6c0551e4b9c7c5399ee15b7c2b2fca0e0f1e5a3d1da2b630fb7f817829d3`,
and the launcher SHA-256 is `42281ea126484aefedfb89be76f44076fba7d45a8727b49572d85880e61daf9a`.
It passed 42 launch comparisons, 2,048 function comparisons, the interpreter
and demand-cache gates, the 31-case component suite, the separately run
private condition case, and 29 unchanged CLI checks. The unmodified JNI VM
creation probe advanced past condition initialization and stopped inside
HotSpot `jio_fprintf`, where guest `vfprintf` rejected a conversion.
The follow-up `tar` listing rerun timed out at 500 seconds. The earlier
package's passing listing took about 23 minutes.

The diagnostic replay identified the format as `[%-*s]`. The package from
`e1ab2ef372ac34db5baaedab55f90451d0985813` supports dynamic width and left
alignment for the existing format conversions. The native and Metal probe
agree on output, exit status, and `vfprintf`'s byte count. It also checks
negative widths and preservation of the next variadic argument. The prior
launcher fails the same probe. The final archive SHA-256 is
`eda1b6caedfcf3ab5a552100116bc1c762191d4f38f87bf0f2565ada5e35516d`, and the
launcher SHA-256 is `130de3a6ece8999a67c00818e6b06f7922e6073f3bf48a58080d9f9b2a930bce`.
This package passed 42 launch comparisons, 2,048 function comparisons, and
all 32 component cases, including two expected failures. The interpreter,
demand-cache, 29 unchanged CLI checks, and compression suite also passed.

The full JNI VM probe now reaches HotSpot's main-stack guard setup. HotSpot
reports an `mprotect` failure for 49,152 bytes at guest address `0x1100c1c0`.
The guest emitted an `hs_err` report and reached the 900-second watchdog
while still in HotSpot's error-reporting path.
The focused `printf-width/main-stack-guard/` probe guards and restores its
first three main-stack pages on native. With shared-cache initialization
enabled, the launcher reports an unaligned base and returns `EINVAL`. The
default launch reports a page-aligned base and returns `ENOMEM`.
Bootstrap metadata currently occupies the bottom of the advertised main
stack. Stack bounds and page-protection ownership need to exclude that
metadata before the guest can install these guard pages.

A warm Azul 26.0.1 `java -version` holdout on `530e90a` timed out after
1,300 seconds without printing a version. The native command exited 0.

See `dyld-uuid/`, `loader-final/`, `loader-signal/`, `runtime-final/`,
`condattr/`, `format-diagnostic/`, and `printf-width/` under
`/Users/ender/code/evamcep/arm64-metal-work/logs/resume-20261202/` for the
package hashes and native/guest receipts.

**Previous priority checkpoint (2026-11-18):** Full ARM64 instruction coverage on Metal and unchanged CLI compatibility remain first, with AppKit last. The immutable package was built from `f174ac0d8d82570505170f33ef71a27ad7d15aa6`. Archive SHA-256 `0a3c725cd334c5039da68a9b2725755ab55380dbd66d65122ca80c9a8e9cc77f`, launcher `deb9ee31a53b2003be9715812783ad8ca5a6f1d78f6485d86f001b24d2451842`, and metallib `35e5d82de90d8d6d27dfdbe54887963d7d769866f338d047b0a1ca726d65b929`. Build and bundle status files both report 0. Package and gate receipts are in `/Users/ender/code/evamcep/arm64-metal-work/logs/sme-next-nprYZ6/release-final/`.

Sixteen focused SME probes matched native in translated and AOT runs, including expected streaming-mode traps. The original ACLE probe reports `za_row0=63 svl32=16`. Additional probes exercise SVCR and TPIDR2 state, ZA transitions and array access, PTRUE patterns, ADDSVL/RDSVL, and short DOT high-index lanes. The interpreter gate confirms byte and halfword LDUMIN/LDUMAX and granule alignment against native. The runtime models a fixed 512-bit streaming vector length. Full ARM64 instruction and SME coverage remain open. CLI, component, and smoke receipts are retained in the package directory without a new aggregate count claim.

**Latest tested voucher package.** Source `03874a64a456955a6c3f1d9517ff109d807986f5`, runtime SHA-256 `879581a8262e978ef466fde7509ddab75e70ea32288e3861f916a0cc63cb43d3`, interpreter metallib SHA-256 `b50509ffac1fef5e63e0eb6c783d3d624d47a0a8e67f3c86799be7f0b3e19434`, archive SHA-256 `4e4cbf843fc5a38479f94df2f575613992c8fe2605f9bed27084391137d060f2`. Receipts: `/Users/ender/code/evamcep/arm64-metal-work/logs/full-gpu-checkpoint-qNqLK4/voucher/`.

**Earlier combined package.** Source `de9a916ede354f25db0674aed0e45781bcda9e2c`, runtime SHA-256 `d97e57defde98e491c4c3a6d2d9bc171e15cf4a4819a5617b28c97ec7a79dc41`, metallib SHA-256 `b50509ffac1fef5e63e0eb6c783d3d624d47a0a8e67f3c86799be7f0b3e19434`, archive SHA-256 `f6cbe49716c009fe4562c44f0b9f792d4050999a1f9185ea86fc7a018f67e550`. The immutable package, `artifacts.sha256` and individual gate receipts are in `/Users/ender/code/evamcep/arm64-metal-work/logs/full-gpu-checkpoint-qNqLK4/release/`.

**Earlier strict CPU-fallback retirement package:** source `204fb08b452553ed57aea9a96a9cae96937fba4f`, runtime SHA-256 `6ffa3a983c2a85c19e907cb6ef4443a2eebe7aac0108206888f37f09666c8e0c`, interpreter metallib SHA-256 `b50509ffac1fef5e63e0eb6c783d3d624d47a0a8e67f3c86799be7f0b3e19434`, archive SHA-256 `9912367d289d5917c16a48f8d2172bb96a33942a9225094bf33d357031f096da`. The local bundle gate passed 42 launch comparisons and 2,048 exact native/GPU function comparisons. The extracted package passed the CFINV, unchanged tee and 25-row component gates on an M4 Pro, macOS 27.2.1 (26B131). Receipts below are relative to `/Users/ender/code/evamcep/arm64-metal-work/logs/full-gpu-checkpoint-qNqLK4/` unless an absolute path is given. The historically promoted package remains source `66d6005`. The later scheduler package at source `ef3be501274d539d4a2396b047e928f9cca012e9` (runtime SHA-256 `eafc77b45c2d16b623fc16ec6863f2338e00f21fc711031a516c950068dc8916`) also passed the bundle, 25/25 exact default components, CFINV, tee and scoped workloop gates. See `scheduler/` for its package and receipts.

## Reproducible envelope and gates

Record source revision; runtime, metallib, package, fixture, and input SHA-256; executable architecture and SDK/minimum OS; macOS product/build, machine and Metal device; argv, environment, launch flags, cwd; native and guest stdout/stderr/raw returncode/normalized status; side effects; timeout and trace. Keep a separate run receipt for each exact runtime. The recorded `b6e8994` example was Apple M4 Pro, macOS 27.2.1; its hashes are below. `COMPATIBILITY.md` used to describe an older `a44fb9c` / macOS 27.0.1 checkpoint; that header is superseded.

Run focused fixtures first, then integration and unchanged binaries. Current gate map:

| Gate | Contract and receipt |
|---|---|
| `make verify-components` | At `204fb08`, 25/25 exact on the immutable extracted runtime: 23 positive, 2 expected-negative, 0 failed or omitted. Receipt: `components/run-20261118T090206Z-fb9c6242/summary.json`. |
| `make verify-framework-components COMPONENT_RUNTIME=<C++ runtime>` | Opt-in framework manifest, separate from the default gate. It requires the AOT interpreter metallib co-located at `<runtime-dir>/resources/interpreter/runtime-interpreter.metallib`. Select `COMPONENT_CASES=objc-startup` for the measured startup pass or `COMPONENT_CASES=objc-timer` for the scoped callback and clean-exit comparison. |
| `make -C cpp verify-sandbox-persona` | The `4be5409` candidate matched native Darwin sandbox decisions for a self `syscall-unix` / `SYS_persona` query (filter 65, flags 0): 0 under the normal profile and 1 under a restricted profile. Null reply returned `EFAULT`, the existing path query matched, and four unsupported variants (different syscall, operation, subject, flags) were rejected. Receipt: `/tmp/arm64-metal-finish.qNqLK4/gui/.build/cpp/sandbox-persona-verify.ecB2Vr/`. |
| `make -C cpp verify-amfi-self-policy` | Candidate `8bb20ec` matched the controlled restricted Darwin self-policy query: AMFI call 90 returned raw `EPERM` with carry set, left the output sentinel and libc errno unchanged, and rejected seven unsupported request shapes. On the restricted native logger path, the development feature remained disabled after denial. Receipts: `/tmp/arm64-metal-finish.qNqLK4/gui/.build/cpp/amfi-self-policy-verify.2BgsJD/` and `appkit-persona/restricted-reexec.native.lldb`. |
| `make -C cpp verify-bank-voucher` | Candidate `a971512` matched native for the default task-bank voucher: the Mach trap and MIG RPC returned the same send right, the first release kept it valid, the last invalidated it, and recreation succeeded. The runtime models this right within the guest. Separate controls verified that extraction, composition, and attachment to a sent Mach message are refused. Receipt: `/tmp/arm64-metal-finish.qNqLK4/gui/.build/cpp/bank-voucher-verify.FnL1kl/`. |
| `make verify-cfinv` | The extracted `204fb08` package passed carry inversion in translated function, translated process and AOT process execution. Adjacent RMIF rejected in both launch modes. The CFINV CPU companion has been removed. Receipt: `packaged-cfinv.log`. |
| `make verify RUNTIME=<C++ runtime>` | C++ launch regression / integration gate, included in the clean bundle release verification below. |
| `make -C cpp verify-interpreter verify-interpreter-demand-cache` | Opt-in AOT interpreter and demand-cache instruction/data retry gates. Both exited 0 in `/tmp/metal-lifecycle-combined.qkAayK/`. |
| Named Mach, TLS, and workloop gates | Read-only Mach memory entry, static TLS reopen, dynamic TLS lifetime, and scoped workloop checks each exited 0 in `/tmp/metal-lifecycle-combined.qkAayK/`; see the measured-scope notes below. |
| `make -j4 bundle METAL_CPP=<metal-cpp headers>` | C++ is the default bundle at `3651b12`; clean release results and both archive names are recorded below. |
| `make verify-dynamic-import-stub DYNAMIC_IMPORT_RUNTIME=<C++ runtime>` | Standalone gate added at `bca9f6c`; current component row `dynamic-import-main-provider` covers local provider loading and call parity in the native/guest comparison below. |
| `make verify-apps` / `make verify-java JDK_HOME=<installed Azul JDK>` | Representative unchanged-app holdouts after contract gates. The former defaults to `brk dyld-sdk plutil tar libz-root libz-provider`. Select `APP_VERIFY_CASES=tee` for the strict GPU append and file-creation workload. JNI is explicit and Java/JNI is separate. Neither gate establishes AppKit behavior. These are diagnostic/release holdouts, not required first-step examples. |

Fixture gates compile their own local sources; no separate app example is needed to invoke them. Run component contracts and C++ gates before selecting a small representative holdout; let the runner receipts own per-run counts.

## Latest component receipts

The promoted package run is `/tmp/metal-lifecycle-combined.qkAayK/components/run-20261117T001217Z-b0847925/summary.json`: 21 selected, 21 exact, zero diagnostic or failed, on one immutable runtime. It used the `f63f633` manifest and runtime SHA-256 `8877627f32a918002cef03197314bcb9eee1982ef38c9359f2ff6c641b0084a4` (same before and after). The promoted `.build/arm64-metal-cpp-macos.tar.gz` has SHA-256 `365186c907efd4b939c3748822e52a206d0ca198343d28e42e9edc641e089834` and contains that runtime.

The later source/manifest run at `/tmp/metal-next-milestone.GiLP0u/components/run-20261117T010050Z-3b02eba0/summary.json` used runtime source `ca87080`, manifest `98e6fed`, and runtime SHA-256 `10ec4d0bcddf6405d1366569e1da163e8973502c110157790378d17e371810aa`: 22 selected, 22 exact, zero diagnostic or failed, with the runtime immutable. It includes the `posix-spawn-cooperative-wait` row. This is not the promoted `.build` package receipt.

The earlier default gate passed 25/25 exact (23 positive, 2 expected-negative, 0 failed, 0 not run) on immutable runtime SHA-256 `cb53fdf690b7aab68b505283196a4f672e26f85335017c9bad5613c79911b948`. The clean release-tree executable and AOT metallib were built for this gate; host was macOS 27.2.1 build 26B131, Mac16,11 / Apple M4 Pro. Receipt: `/tmp/arm64-metal-completion.Uyas4B/release-receipts/receipt.md`; the exact 25-row case list is `/tmp/arm64-metal-completion.Uyas4B/release-receipts/component-list.txt`; per-case streams, statuses, hashes and summary: `/tmp/arm64-metal-completion.Uyas4B/release-receipts/component-results/run-20261117T232711Z-aa363d92/`. Both dyld add-image rows are among the 25 exact matches. Their stable comparisons intentionally omit initial enumeration cardinality; the reentrant row also does not assert initial callback replay.

The clean C++ default `make -j4 bundle METAL_CPP=...` run at `3651b12` exited 0 with 42 launch comparisons and 2,048 exact function matches. It created both `arm64-metal-cpp-macos.tar.gz` and `arm64-metal-macos.tar.gz`; extracted AOT CSEL returned 42 from both on runtime SHA-256 `cb53fdf690b7aab68b505283196a4f672e26f85335017c9bad5613c79911b948`. Receipt: `/tmp/metal-cpp-release-verify.kisEGl/bundle.log`. These are isolated verification archives; the historical promoted `.build/arm64-metal-cpp-macos.tar.gz` remains source `66d6005`, SHA-256 `365186c907efd4b939c3748822e52a206d0ca198343d28e42e9edc641e089834`.

The earlier opt-in `objc-timer` run `/tmp/metal-framework-integration.LJouHi/objc-baseline/run-20261117T220509Z-1ecc0627/summary.json` is a historical red: native emitted four markers and exited 0, while the AOT Metal guest with shared-cache initializers enabled timed out after 300 seconds before its first marker, with empty stdout/stderr.

**Objective-C shared-cache startup — done at measured scope.** Commit `e7ae4b1` limits initial Objective-C registration to loaded images. The initial seven loader-eager paths matched native, versus 500 previously observed. The opt-in `objc-startup` case passed exact stdout, stderr, raw return code, and status 0 on immutable runtime `cb53fdf690b7aab68b505283196a4f672e26f85335017c9bad5613c79911b948`; guest duration was 189.555s, native CPU reference 0.045s. Receipt: `/tmp/metal-framework-integration.LJouHi/objc-startup/run-20261117T222204Z-630b7090/summary.json`.

**Objective-C timer callback and shutdown — passed at measured scope.** The scheduler-only candidate `8c834b0` delivered the raw workqueue timer but stopped the Objective-C worker at PC 0 (`timer-baseline/pollobjc.err`). The callback fix subsequently committed at `33a7d32` passed the unchanged opt-in `objc-timer` case with a warm kernel cache and the original two-second callback deadline. Native and strict AOT guest emitted `main`, `objc ready`, `callback`, `clean exit`, with identical stdout, empty stderr, and raw exit 0. The frozen candidate runtime SHA-256 was `244b66b99ea05a1b04d303363761f470a2bd46d8bfe998add0bdbe7245f0b6d9`; the pre-commit run metadata records base HEAD `8c834b0`. Receipt: `/tmp/arm64-metal-finish.qNqLK4/timer-results/manifest-locked/run-20261118T091507Z-4d983d08/summary.json`. The extracted integration package at source `062bbb644db27e0035e7556b3a87bb333af817de`, runtime SHA-256 `2525a6374499aa17116f404910b695505e64924c637321d381753ad319f29c51`, then passed both `objc-startup` and `objc-timer` exactly (2/2). Receipt: `timer/framework/run-20261118T091945Z-c9f0b5bb/summary.json`. Cold-cache completion within the deadline and general workloop semantics remain unverified.

**Local dyld add-image notifications — passed at measured scope.** In the 25-row run above, `dyld-add-image-local-dylib-stable` exactly matched native/guest stdout, stderr, and status for the local root/dependency notification order (`A_R, A_D, C_D, C_R`), failed-load no-callback control, two added images, valid headers/slides, and provider value 42. `dyld-add-image-reentrant-stable` exactly matched the same streams/status for the reentrant order (`A_R, A_N, A_D, C_D, C_R`) and three added images. Focused two-row receipts are also in `/tmp/arm64-metal-completion.Uyas4B/dyld-receipts/components-retry/run-20261117T232317Z-9c546e22/summary.json`. Plain initial enumeration differs: the legacy oracle counted 82 native images and 1 guest image; that cardinality is deliberately excluded from stable comparisons. This does not establish full image enumeration or initial callback replay parity.

The historical promoted package receipt remains `/tmp/metal-lifecycle-combined.qkAayK/`; its archive identity is unchanged. The `98e6fed` manifest's 22/22 receipt above and later 23-row default receipt are separate runtime results.

## Contract matrix

| Boundary | Observed evidence (scoped) | Red, architectural, or unverified boundary |
|---|---|---|
| ARM64 ISA and Metal execution | Baseline C++ runtime `19ac4947698a32c80096bbd49f6220e559775061cf3a3c134854c3170f609b00`: `make verify RUNTIME=<C++ runtime>` and both interpreter gates exited 0; package digest and receipt paths above. Historical `b6e8994` additionally recorded 42 launch comparisons and 2,048 function matches with a different runtime SHA `50f8d65d3ea6c03b49f8ea0537c429031d9e8601bab74f29cd68f3592713af96`; receipt `/tmp/metal-thread-resume.E1NxHc/signal-final*`. Named typed interpreter operations and packet fixtures are enumerated in `LEDGER.md`. | Named positives only; no full ISA guarantee. Unsupported instructions reject, with no guest CPU fallback. Other SIMD, FPCR/FPSR, and faults outside named fixtures remain unverified. |
| Mach-O, dyld, shared cache, startup | The 25-row default run includes exact local dylib and reentrant add-image notification matches; plain initial enumeration measured 82 native images versus 1 guest image. Opt-in `objc-startup` passed at the measured scope. | Full initial enumeration and replay remain unverified. The scoped warm-cache `objc-timer` pass is recorded above. Named-load and lazy Objective-C notifications, full bootstrap, unload/finalizer lifecycle, other chained-fixup encodings, and broad framework startup remain unverified. |
| VM, heap and memory protection | Historical named VM bounds, heap-growth and protection controls. The current `mach-vm-memory-entry` fixture passed exact native/guest stdout, stderr and status in the 21-row run on runtime `8877627f…1b0084a4`; the separate named Mach gate also exited 0. | This qualifies only the read-only memory-entry fixture. General `mmap`/Mach VM backing, shared/object mappings, remap/inheritance, partial effects and signal equivalence remain open. |
| POSIX files and descriptors | Manifest rows `raw-open-nocancel`, `open-append-and-cleanup`, `raw-fd-lifecycle`, `mkdtemp-contract`, and `open-variadic-mode-contract` passed exact native/guest comparisons in the latest receipts; they assert syscall errors, shared dup offset/fstat/close, append bytes/offset, unique 0700 temp dirs/cleanup and variadic mode behavior. Raw-fd input is fixed and hashed. | Directory races, ACL/xattrs beyond named probes, arbitrary filesystems, and all descriptor inheritance are open. |
| Page size and worker registration | The page-size controls matched at 16,384 bytes. The raw `bsdthread_register` probe previously exited 11 because its fixture required a zero return. Darwin can return a nonnegative feature mask. After the assertion correction (`63bd241`), the raw guest worker callback passed (0); the public libpthread callback also matched native output and exit 0. Receipts: `timer-baseline/workq-raw-before.status`, `timer-baseline/workq-raw.{out,status}`, `timer-baseline/public.{out,status}` and `/tmp/arm64-metal-finish.qNqLK4/timer-results/workq-native.{out,status}`. | General worker registration and reuse remain unverified. |
| Darwin IPC, sockets and event queues | The scoped QoS/debounce, worker delivery/owner return, Unix-socket and task-exception-port controls passed. The timer candidate also delivered a registered workqueue timer with a runnable guest thread; see the separate timer receipts above. | General workloop behavior, Mach rights transfer, valid exception delivery and external TCP/DNS/TLS remain open. |
| Threads, workers, signals and TLS | The 21-row run includes exact `dynamic-tlv-main-provider`; the separate TLS gate passed static TLS reopen and dynamic TLS template/per-thread isolation/dlclose (`/tmp/metal-lifecycle-combined.qkAayK/tls.log`). Historical `mainq` and `sigsuspend-two-waiters` matched native. | One-at-a-time guest dispatch is architectural; parallel scheduling, cancellation, async host I/O, general dynamic TLS callbacks and broader cache initializer/Mach-O TLS integration remain open. |
| Process exit and signal termination | Commit `8e86743` restores OS-level signal returncode. In the latest receipts, `default-brk-termination` and `ordinary-exit-133-control` distinguish raw returncodes `-5` vs `133`, with both normalized to `133`; the final BRK row matches stdout/stderr exactly. | These controls prove process termination status, not signal `si_addr`/fault-PC address parity. **Default-signal `__TEXT` semantics remain a separate review item:** guest PC is in guest Mach-O text while the CLI re-raises a host signal. Do not infer address parity from matching raw status and streams. |
| Process tree and exec | The full launch gate includes exact `/usr/bin/true`, `/usr/bin/false`, `/bin/cat`, and `/usr/bin/cksum` controls; the default suite's `posix-spawn-cooperative-wait` and `posix-spawn-pipeline` rows also pass exact stdout/stderr/status comparisons. On the combined runtime, a focused same-PID `execve` control exited 0 natively and in the guest: after the parent established an inherited writable FD and a `FD_CLOEXEC` FD, the replacement observed the same PID, exact argv/environment, inherited write access, closed close-on-exec FD, and reset caught signal disposition. Guest failed replacements reported `ENOENT` then `E2BIG`; the E2BIG case preserved the old image and descriptor flags. This is a fixture-scoped result; it does not establish native E2BIG parity for the near-limit argument. Ordinary `posix_spawn` controls remain in the full launch gate. | The `fork()` import passed the single-threaded, cache-off private-memory and inherited-pipe fixture below. Raw Darwin fork and unrestricted fork remain unqualified. General child I/O/status, arbitrary spawn attributes/actions, and descriptor/environment inheritance beyond the named controls remain open. Guest AppKit and JVM startup remain open. Receipts: `/tmp/arm64-metal-completion.Uyas4B/qualification2-receipts/`, `/tmp/arm64-metal-completion.Uyas4B/exec-atomic-full-receipts/`, and `/tmp/arm64-metal-completion.Uyas4B/workq-contract-receipts/`. |
| Network | The 21-row run includes exact native/guest matches for `af-unix-socket-lifecycle` and `af-unix-stream-socketpair` on runtime `8877627f…1b0084a4`; the socketpair fixture checks bidirectional stream I/O and EOF. | No external network compatibility claim. Native-only fixtures or source implementation alone are not guest differential evidence. |
| Security, signing and pointer authentication | `verify` rejects unsigned authenticated branch; ledger has named native/Metal PAC and csops cases, selected signed callbacks, JIT policy fixtures. Manifest rows `scalar-fp-compare-exceptions` and `simd-fp-minmax-nan` add exception/NaN numerical contracts; they are not PAC evidence. | PAC is software modeled, not hardware PAC. Signing status is based on guest static metadata; foreign/live kernel status, all entitlements, real JIT applications and general dynamic-TLS callbacks remain open. |
| GUI/AppKit and packaging | Native `appkit-window-positive.m` exited 0 after WindowServer listed its offscreen window, 96×96 PNG pixels matched, AppKit dispatched its event, and the window closed. On the separately tested `c4de7ef` strict runtime, enabling shared-cache bootstrap and initializers advanced past the earlier allocator fault. The focused NSObject fixture matched all native markers (zone, calloc, object) and exited 0. | On `de9a916`, the unchanged guest exited 1 at a self `syscall-unix` sandbox query (filter 65, flags 0). A marked run reached `main` and `autoreleasepool-ready`, then stopped during `[NSApplication sharedApplication]` at the same query. With the persona query implemented, a strict startup trace during `[NSApplication sharedApplication]` recorded the real self-persona allow decision and then reached AMFI call 90 (`appkit-persona/strict-amfi-boundary.log`). The unchanged AppKit replay on AMFI candidate runtime `ba91ade0…648d4ad` advanced past persona and AMFI, then terminated with SIGTRAP (133) during task-bank voucher initialization. Receipts: `appkit-amfi/guest.err` and `appkit-amfi/task-voucher-recipe.txt`. On the voucher package, the guest created its default task-bank voucher. Mach message `0x400000cf` to the guest bootstrap port attached the voucher, which the guest IPC implementation refused to transfer. The resulting Apple diagnostic reached unsupported `__dyld_get_image_uuid` (dyld vtable slot 59). The unchanged guest exited 1 at 11:08:26 UTC with empty stdout and no PNG. Native exited 0 with the WindowServer, PNG, event and shutdown receipts. General Mach bank-voucher transfer and guest WindowServer acceptance remain open. See `voucher/appkit/`. Receipts: `appkit-release/guest.{err,out,rc}`, `appkit-release/marked-old-runtime-trace.log`, `appkit-release/native.out` and `gui-baseline/zone-full.{out,rc}`. |

## Differential decision order

1. Establish the native positive and assert output, errors, status, side effects, and raw returncode in the fixture itself.
2. Run the matching Metal case with a bounded timeout and frozen runtime; preserve each stream/status and boundary trace separately. A guest negative is meaningful only if its native positive control ran and passed.
3. If a contract fails, localize the first divergent service/instruction from the trace; keep a small reusable fixture before replaying an unchanged binary.
4. After contract gates, choose one representative unchanged holdout whose first dependency overlaps a validated boundary. Increase its input or thread complexity only after its smallest control passes; decompression is one useful workload family, not a required example list or gate prerequisite.
5. Then qualify startup/cache/framework clients, JNI/JVM, and GUI independently. Record red, intentional architectural exclusion, and unverified separately; a later pass supersedes only the exact case/runtime it reruns.
6. Acceptance milestones, in order:
   1. **Scoped child wait — done:** the 23-case default run includes exact native/guest output and status for `posix-spawn-cooperative-wait`; this does not qualify general child I/O/status or fork/exec.
   2. **Scoped standard-descriptor pipeline — done:** runtime `35b59d9` with manifest `2ccd366` passed 23/23 exact on immutable runtime SHA-256 `5ab4eb4b556762ca5fb83ed157bbfeceed1b42f5c93863e27c093f59dee6ea2a`; receipt: `/tmp/metal-cli-pipeline.RUlFgw/components/run-20261117T012151Z-d36a68cd/summary.json`. The native run output matched exactly for the scoped `stdio` `dup2`/`close` case. This does not establish general descriptor inheritance or fork isolation. The promoted package identity above remains `66d6005`.
   3. **Objective-C shared-cache startup — done at measured scope:** seven loader-eager paths matched native and `objc-startup` passed exact streams/status. **Scoped Objective-C timer callback and clean exit — passed:** see the warm-cache receipt above; named-load and lazy Objective-C notifications remain unverified.
   4. **C++ default bundle — done at measured scope:** `make -j4 bundle` passed the isolated release gate above; this does not replace the historical promoted archive identity.
   5. **Unchanged CLI — passed for `/usr/bin/tee -a` on the extracted `204fb08` package.** Native and strict AOT guest both exited 0 with empty stderr, wrote the same 69,646-byte binary input to stdout and a new file, and preserved the eight-byte prefix in the appended file. Receipt: `apps/run.QzTQM3/`. Guest AppKit window acceptance remains open.

   6. **Scoped fork isolation — passed on candidate `6682a34b1cdd577dae6c38e02491cabcd4b60bb1`.** On one cache-off, single-threaded guest image, imported `fork()` resumed in a fresh Metal process. Parent and child observed the same real child PID through inherited pipes and retained independent private stack, global and heap values after each side wrote. The parent observed a blocked child through `WNOHANG`, reaped exit 37, and received `ECHILD` on a second wait. Native and guest matched stdout, empty stderr and exit 0 on immutable candidate runtime SHA-256 `ccc91a7d2fdf9d29252ec53224f03756664901793ebf9677e27247d5ddcec8c4`. Receipt: `/tmp/arm64-metal-finish.qNqLK4/fork-final/run-20261118T092349Z-e328b372/summary.json`. A separate failed child-start control observed guest `EAGAIN`, no remaining child, the same seven host file descriptors, and a successful retry that reaped exit 37. Receipt: `/tmp/arm64-metal-finish.qNqLK4/fork-final-controls/recovery.out`. Raw fork, multithreaded processes, shared-cache guests and general process-state inheritance remain outside this result.

## Pointer-signing and parent context

Address-diverse signed pointers are context-sensitive: preserve the guest pointer, key, modifier, and storage/parent address used to sign; do not treat a signed child value as interchangeable with the same raw address or with a token signed for another parent slot. The current runtime models selected authenticated pointers in software (token bucket plus guest address/modifier), not Apple hardware PAC. `LEDGER.md` records specific positive evidence for address-diversified stack probes and signed callbacks, plus selected wrong-key/modifier/unsigned negatives; each remains fixture-scoped. For a new pointer path, compare signed value, authentication result, and failure behavior using the exact parent/storage context on native and Metal.

## Current qualification statement

At `03874a6`, the bundle passed 42 native launch comparisons and 2,048 native/GPU function comparisons. The packaged runtime passed 25/25 default cases, 2/2 warm-cache Objective-C startup/timer cases and 1/1 scoped fork isolation. The CFINV, unchanged tee, workloop delivery, sandbox persona, AMFI self-policy and guest-local bank voucher gates passed. Native and guest trap-fixture output also matched byte for byte. The `voucher/` directory holds `bundle.log`, `components.log`, `framework.log`, `fork.log`, `packaged-tee.log`, `workloop-cfinv.log`, `focused.log` and `traps.diff`. The separate unchanged AppKit run exited 1 as recorded in the GUI row.

At `de9a916`, the bundle passed 42 native launch comparisons and 2,048 native/GPU function comparisons. Both interpreter gates exited 0, including demand-cache. The extracted runtime passed 25/25 default components, 2/2 warm-cache framework cases (Objective-C startup and timer callback/clean exit), and 1/1 scoped fork isolation. CFINV, unchanged tee, and four scoped workloop/kevent gates also passed. The release directory contains `bundle.log`, `interpreter.log`, `components.log`, `framework.log`, `fork.log`, `packaged-cfinv.log`, `packaged-tee.log` and `workloop.log`.

The same package rejected all four malformed fork inputs. Failed child initialization returned `EAGAIN`, left no child and preserved the seven open descriptors; retry reaped exit 37. Failed exec preserved the old image and descriptor flags; successful exec retained the PID and matched the expected argv, environment and descriptor behavior. See `release/fork-header.log`, `release/fork-recovery.out` and `release/exec-guest.out`. Guest AppKit window acceptance remains open, alongside general fork, workloop, JVM startup and broad macOS compatibility.
