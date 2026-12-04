# PRD27.3 PRD24 Verifier Identity Addendum

## Correction

The earlier blocked-attempt report and evidence contain a transcription error in the expected PRD24 verifier SHA-256. The incorrect value was:

`76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50f7b5a959`

The historically recorded and currently observed approved value is:

`76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`

The difference is the transposed `b` and `f` in the final portion of the earlier expected string. The existing failed-attempt report and evidence were not overwritten.

## Identity evidence

- Approved path: `/tmp/fyp-prd272-live-check`
- Observed size: 744,048 bytes
- Mode: `775`
- Build ID: `4da90de1f312ef68115aa0e54892444ef1ef4482`
- Observed SHA-256: `76cfe7b07e8a8820ea2b47f2e67bf2609b9aaa801e2dd3955b1dfa50b7f5a959`
- The same hash is recorded in the preserved PRD27.2-R2, PRD27.2.3, PRD27.2.6, PRD27.2.7, and accepted PRD27.2.8 evidence.
- The preserved wrapper source delegates to the existing production implementation. No PRD24 source or binary was modified or replaced.

A separate standalone rebuild from the preserved wrapper and production implementation did not reproduce the exact ELF hash. The current verifier identity is authenticated by its exact match to the historical approved hash and records; bit-for-bit build reproducibility remains unconfirmed. No alternate verifier identity was approved.

## Use in the subsequent isolated run

The verifier hash was checked again before the run. The unchanged verifier passed against the fresh isolated namespace preflight process and against the actual approved SITL PID before mission traffic and after the mission transactions. See `LAYER_4_PRD27.3_SITL_MISSION_RUN2_ACCEPTANCE_REPORT.md` and the accompanying RUN2 PRD24 evidence.
