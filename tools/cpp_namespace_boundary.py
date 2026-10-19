"""Shared source-gate patterns for the private interpreter namespace."""

# C++ permits both whitespace and comments between qualified-name tokens.
_TOKEN_GAP = r"(?:\s|/\*[\s\S]*?\*/|//[^\r\n]*(?:\r\n|\r|\n|$))*"
LEGACY_CORE_NAMESPACE_PATTERN = (
    rf"\bLua{_TOKEN_GAP}::|\bnamespace\b{_TOKEN_GAP}Lua\b"
)
INTERNAL_NAMESPACE_PATTERN = (
    rf"(?:{LEGACY_CORE_NAMESPACE_PATTERN}"
    rf"|\bluax{_TOKEN_GAP}::{_TOKEN_GAP}core\b"
    rf"|\bnamespace\b{_TOKEN_GAP}core\b)"
)
