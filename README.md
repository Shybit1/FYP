# Five-layer UAV mission-processing framework

An **offline prototype** that turns a typed or spoken command into a validated trajectory, with simulated execution. It does not command a real flight controller.

| Layer | Folder | Status |
|---|---|---|
| 1. Command interpretation | `CNL-Normalizer-main/`, `voice/` | Typed commands; voice input is a standalone script |
| 2. Validation | `CFR-Validator-main/` | C++ validator |
| 3. Trajectory generation | `CFR-Validator-main/` | Formation change is not supported |
| 4. Flight-controller interface | `CFR-Validator-main/src/ardupilot/` | Fake transport and SITL work only; real MAVLink dispatch is not implemented |
| 5. Fault monitoring | `CFR-Validator-main/src/layer5/`, `research/layer5/` | C++ advisory logic; the Python classifier is separate and trained on simulated data |

## Setup

Needs Linux, Python 3, CMake, a C++ compiler, GoogleTest, nlohmann-json and Node.js.

    sudo apt install cmake g++ libgtest-dev nlohmann-json3-dev nodejs
    python3 -m venv .venv
    source .venv/bin/activate
    pip install -r voice/requirements.txt -r research/requirements.txt

## Run

Guide demo (mock Layer 4), then open http://127.0.0.1:8010/guide.html:

    bash demo/run_guide_demo.sh

Offline build and test run (no simulator or aircraft):

    bash demo/run_level1_closure.sh

Voice command (prints the parsed command, executes nothing):

    python voice/voice_l1.py recording.wav --model /path/to/whisper-tiny-drone

Model weights are not stored in this repository.

## Limitations

- Offline and simulated only. Not flight ready.
- Only a limited set of English commands is supported.
- The Layer 5 classifier is not a Bi-LSTM and is not part of the C++ Layer 5. On noisier, shifted simulated data it raised more false alarms than a simple threshold (see `research/layer5/README.md`).
- An isolated SITL mission upload is recorded in `demo/results/`, with verdict NOT READY.
