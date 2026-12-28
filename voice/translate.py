"""Map spoken phrasings to Layer 1 wording.

Only a WHOLE sentence that matches a rule is translated. Anything else returns None
and is rejected, so extra words ("... if battery is low") are never silently dropped.
Relative moves ("climb 35 feet") are not turned into absolute ones ("climb to 35 feet").
No altitude reference (AGL/AMSL) is ever added.
"""
import re

LEAD = r"(?:now|please|okay|ok|alright|kindly|drone|hey drone|go ahead and|i need you to|can you|could you)"
TAIL = r"(?:please|now|immediately|right away|for me)"
NAMES = ("alpha|bravo|charlie|delta|echo|foxtrot|golf|hotel|india|juliett|kilo|lima|mike|november|"
         "oscar|papa|quebec|romeo|sierra|tango|uniform|victor|whiskey|xray|yankee|zulu")
UNIT = r"(meters|metres|feet)"

RULES = [
    (r"(?:return|go back|come back|fly back|head back)(?: to)? (?:home|base)", "RETURN HOME"),
    (r"(?:return|head back) to the (?:takeoff|starting) point", "RETURN HOME"),
    (r"return to home|rtl", "RETURN HOME"),
    (r"abort(?: mission)?", "ABORT"),
    (rf"(?:go|fly|navigate|head|proceed) to (?:waypoint )?({NAMES})", r"GO TO WAYPOINT \1"),
    (rf"(climb|descend) to (?:an altitude of )?(\d+) {UNIT}( agl| amsl)?", r"\1 TO \2 \3\4"),
    (r"(loiter|hold|hold position) for (\d+) (seconds|minutes|hours)", r"\1 FOR \2 \3"),
    (r"formation (wedge|diamond|line|echelon|column)", r"FORMATION \1"),
]

def translate(text):
    s = re.sub(r"[,!?]|\.(?!\d)", " ", text.lower())
    s = " ".join(s.split())
    s = re.sub(rf"^(?:{LEAD} )+", "", s)
    s = re.sub(rf"(?: {TAIL})+$", "", s)
    for pattern, out in RULES:
        m = re.fullmatch(pattern, s)
        if m:
            cmd = re.sub(r"\\(\d)", lambda g: m.group(int(g[1])) or "", out)
            return cmd.upper().replace("METRES", "METERS")
    return None
