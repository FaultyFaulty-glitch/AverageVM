# AverageVM: experimental A12Z port

This branch retains the Henge engine and upstream GPL attribution. It does not depend on Hypervisor.framework or QEMU TCG for guest execution.

## First changes

- Filter selected optional guest ISAR0/ISAR1 fields against host sysctl feature flags, once per process. Preserve the original advertised upper bounds and emulated features. The profile is logged to stderr.
- Permit the four 2020 A12Z iPad Pro model identifiers through the app's existing chip check and label the support experimental.
- Keep the upstream memory and screen controls. Start with 3 GB guest RAM, two vCPUs and a performance-resolution display if available; reduce the guest allocation if iPadOS terminates the app.

## Known limitations

Feature masking only helps guest code that checks CPU features. The translator still copies many instructions directly; guest binaries may require unsupported instructions unconditionally. The full emitted-instruction audit, correct software fallbacks, GPU compatibility, and actual iPad testing remain outstanding. The host feature filtering is not a comprehensive architectural CPU model. Monterey currently installs upstream but does not reach a visible desktop. Linux needs a separate machine model or suitable firmware and drivers.

## Validation

1. Build and run the upstream Mac engine tests on Apple silicon (`make test`). Verify that existing supported devices still work and review the logged guest ISA fields.
2. Build the iOS app using the upstream build instructions. On a real A12Z, confirm the experimental notice and capture the guest ISA log. Use a fresh disposable guest disk, not an existing VM snapshot.
3. Try a supported Ventura restore as a baseline or an imported Monterey guest for older-system experiments. Capture boot logs, any illegal-instruction crash report, guest memory pressure and graphics progress. Do not infer successful desktop support from installation alone.
4. Decode any unsupported guest instruction from a reproducible crash, add a semantically correct translation and regression test before claiming support.
5. Benchmark against UTM TCG using the same guest workloads, vCPU count and RAM; report boot time, CPU throughput, and peak memory separately.

No A12Z boot or speed improvement has been verified at this stage.

## CI build

Pushes to `a12z-compat` trigger the Build Henge IPA workflow. The IPA is available in the workflow artifacts after a successful run; a successful build does not establish A12Z boot compatibility.
