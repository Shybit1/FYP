# 09 - Regression Verification

## Frozen release

- HEAD: `76f052586d107cf8c6e8a433f1678aeef453878c`
- Tag: `v1.0.0-offline`
- Branch: `package-b-work-20261205`

No release source or tag was changed.

## Build result

Pinned header generation succeeded, followed by a compile failure in the existing adapter test's SYS_STATUS pack call. This must be corrected before a pinned-header test build can pass. Existing CTest log files may record the failed invocation.

## Passive probe

The probe implementation is read-only and captures loopback datagrams, but the initial capture lacked all canonical readiness prerequisites. No arm, mission, mode or flight command was issued.
