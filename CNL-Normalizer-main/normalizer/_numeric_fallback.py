"""Small, offline number-word parser used only when optional word2number is absent.

It intentionally accepts a conservative subset of English cardinal numbers and
raises ValueError for unsupported phrases instead of inventing a numeric value.
"""
from __future__ import annotations

ONES = dict(zip("zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen".split(), range(20)))
TENS = dict(zip("twenty thirty forty fifty sixty seventy eighty ninety".split(), range(20, 100, 10)))
SCALES = {"thousand": 1000, "million": 1000000, "billion": 1000000000}


def word_to_num(text: str) -> int:
    if not text or not text.strip():
        raise ValueError("Empty number")
    tokens = text.lower().replace("-", " ").split()
    if len(tokens) == 1 and tokens[0].isdigit():
        return int(tokens[0])
    total = 0
    group = 0
    previous = None
    used_number = False
    highest_scale = float("inf")
    last_conjunction = False
    for t in tokens:
        if t == "and":
            if not used_number or last_conjunction:
                raise ValueError("Misplaced conjunction")
            last_conjunction = True
            continue
        last_conjunction = False
        if t in ONES:
            if previous in {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen", "zero"}:
                raise ValueError("Repeated units")
            group += ONES[t]
        elif t in TENS:
            if previous in TENS or previous in ONES:
                raise ValueError("Repeated tens")
            group += TENS[t]
        elif t == "hundred":
            if not (1 <= group <= 9) or previous == "hundred":
                raise ValueError("Unsupported hundred")
            group *= 100
        elif t in SCALES:
            value = SCALES[t]
            if value >= highest_scale or group <= 0:
                raise ValueError("Unsupported scale sequence")
            total += group * value
            highest_scale = value
            group = 0
        elif t.isdigit():
            if len(tokens) != 1:
                raise ValueError("Mixed digits and cardinal words")
            return int(t)
        else:
            raise ValueError("Unknown number word")
        previous = t
        used_number = True
    if last_conjunction or not used_number:
        raise ValueError("Incomplete number")
    return total + group
