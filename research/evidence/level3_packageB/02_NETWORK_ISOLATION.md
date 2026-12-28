# 02 - Network Isolation

## Isolation mechanism

A user network namespace was used with loopback enabled. No external route was configured. The namespace capture ran SITL and pymavlink on loopback only.

## Observed listener

- TCP `0.0.0.0:5760`
- Process: `arducopter`
- Namespace capture PID: 24365

## Assessment

Namespace containment satisfies the Package B evidence environment. It does not prove that the SITL binary's host-level listener is loopback-only. The wildcard listener remains a direct-binding hardening blocker for host deployment.

No public forwarding or physical aircraft communication was used.
