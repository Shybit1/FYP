"""
Canonical Aero — normalizer package.
Provides the deterministic command-normalization pipeline used by Layer 1.
"""

from . import cleaner
from . import entities
from . import numbers
from . import stopwords
from . import synonyms
from . import units


def normalize(text: str) -> str:
    """Normalize a raw natural-language command to a canonical, parser-ready form."""
    if not text or not text.strip():
        return ""

    t = cleaner.clean(text)
    t = synonyms.replace_synonyms(t)
    t = numbers.normalize_numbers(t)
    t = units.normalize_units(t)
    t = stopwords.remove_stopwords(t)
    t = entities.normalize_entities(t)
    t = cleaner.clean(t)
    return t.upper()


__all__ = ["normalize", "cleaner", "synonyms", "numbers", "units", "stopwords", "entities"]
