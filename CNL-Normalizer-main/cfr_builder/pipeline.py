from constraint_extractor import extract_constraints
from grammar_parser import parse

from .builder import build_cfr


def build_cfr_from_command(command: str) -> dict:
    """Run the Layer 1 normalize, parse, extract, and canonical-build stages."""
    from normalizer import normalize

    normalized = normalize(command)
    parsed = parse(normalized)
    constraints = extract_constraints(parsed)
    return build_cfr(parsed, constraints)
