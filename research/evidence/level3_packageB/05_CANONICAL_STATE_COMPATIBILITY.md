# 05 - Canonical State Compatibility

The existing canonical handoff requires fresh WGS84 position, AMSL altitude, NED velocity and GPS true-north heading, with 1000 ms snapshot skew and 3000 ms freshness limits.

The initial capture did not include those required streams, so canonical state could not be generated or marked READY.

Altitude must remain classified as WGS84 latitude/longitude, AMSL altitude, above-home relative altitude or explicit AGL. The implementation does not infer AGL from above-home.
