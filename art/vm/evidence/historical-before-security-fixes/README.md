# Historical artifact before the security fixes

These records describe artifact 15551682915 from code commit
42abf09d2d18908b59d988626ec39ba478eed287, CI run
[46766599254](https://github.com/4pdara/androdos/actions/runs/46766599254).
They are retained as historical evidence, including the two executable-stack
findings in libart.so and libunwindstack.so. This artifact also predates the
selected JNI and runtime-image backports and the three JNI regression cases.
It is not the accepted security-fixed artifact.

The current accepted build is recorded in
[security-ci-build-report.json](../security-ci-build-report.json) and its exact
artifact replay in [security-ci-artifact-replay.json](../security-ci-artifact-replay.json).
