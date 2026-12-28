# Voice input for Layer 1

audio -> fine-tuned Whisper -> whole-sentence translation -> Layer 1. Prints only; executes nothing.

Setup (needs ffmpeg):

    pip install -r voice/requirements.txt

Run from the repo root:

    python voice/voice_l1.py recording.wav --model ~/fyp/whisper-tiny-drone

Test:

    python -m pytest voice -q

Model weights are not stored in Git.
