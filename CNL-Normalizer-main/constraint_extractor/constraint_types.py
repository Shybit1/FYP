"""
constraint_types.py — Typed constraint objects for Layer 1.

Each constraint is a separate, immutable dataclass representing an explicit
operator restriction. The extractor produces these from parse results.

The supported types are the five canonical CFR v1.0 constraint kinds.
"""

from dataclasses import dataclass
from abc import ABC, abstractmethod


class Constraint(ABC):
    """Base class for all typed constraints."""

    @abstractmethod
    def to_dict(self) -> dict:
        """Convert constraint to dictionary representation."""
        pass


@dataclass(frozen=True)
class NoFlyZoneConstraint(Constraint):
    """
    No-fly-zone constraint: operator specifies zones to avoid.
    Entity must be a known waypoint/zone identifier.
    """
    entity: str  # e.g., "ALPHA", "SECTOR_BRAVO"

    def to_dict(self) -> dict:
        return {"type": "no_fly_zone", "entity": self.entity}


@dataclass(frozen=True)
class MaxSpeedConstraint(Constraint):
    """Maximum speed constraint."""
    value: float
    unit: str  # KMH, MPH, MPS, KNOTS

    def to_dict(self) -> dict:
        return {"type": "max_speed", "value": self.value, "unit": self.unit}


@dataclass(frozen=True)
class MinSpeedConstraint(Constraint):
    """Minimum speed constraint."""
    value: float
    unit: str  # KMH, MPH, MPS, KNOTS

    def to_dict(self) -> dict:
        return {"type": "min_speed", "value": self.value, "unit": self.unit}


@dataclass(frozen=True)
class MaxAltitudeConstraint(Constraint):
    """Maximum altitude constraint."""
    value: float
    unit: str  # METERS, FEET

    def to_dict(self) -> dict:
        return {"type": "max_altitude", "value": self.value, "unit": self.unit}


@dataclass(frozen=True)
class MinAltitudeConstraint(Constraint):
    """Minimum altitude constraint."""
    value: float
    unit: str  # METERS, FEET

    def to_dict(self) -> dict:
        return {"type": "min_altitude", "value": self.value, "unit": self.unit}
