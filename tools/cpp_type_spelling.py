"""Canonical spellings for exact public C++ type aliases used by source gates.

Only explicitly qualified public aliases are equivalent to the standard types.
Unqualified and other-namespace names require scope-aware analysis by callers.
"""

from __future__ import annotations

import re


PUBLIC_TYPE_SPELLINGS = {
    "usize": "std::size_t", "isize": "std::ptrdiff_t",
    "i8": "std::int8_t", "i16": "std::int16_t", "i32": "std::int32_t", "i64": "std::int64_t",
    "u8": "std::uint8_t", "u16": "std::uint16_t", "u32": "std::uint32_t", "u64": "std::uint64_t",
    "f32": "float", "f64": "double", "CharPtr": "const char*",
    "Str": "std::string", "StrView": "std::string_view", "Vec": "std::vector",
    "HashMap": "std::unordered_map", "HashSet": "std::unordered_set",
    "Map": "std::map", "Set": "std::set", "Opt": "std::optional", "Arr": "std::array",
    "Span": "std::span", "Ptr": "std::shared_ptr", "WPtr": "std::weak_ptr",
    "UPtr": "std::unique_ptr", "Func": "std::function", "Var": "std::variant",
    "Expect": "std::expected", "Unexpect": "std::unexpected",
    "Atom": "std::atomic", "Mtx": "std::mutex", "SLock": "std::scoped_lock",
}
_RAW_STRING_START = re.compile(r'R"([^\s\\()]*)\(')


def erase_non_code(source: str, *, comment_ranges: list[tuple[int, int]] | None = None) -> str:
    """Mask non-code, optionally recording real comment ranges at source offsets."""

    result = list(source)
    index = 0
    length = len(source)

    def erase(first: int, last: int) -> None:
        for position in range(first, last):
            if result[position] not in ("\r", "\n"):
                result[position] = " "

    while index < length:
        if source.startswith("//", index):
            end = index + 2
            while end < length:
                newline = re.search(r"\r\n|\r|\n", source[end:])
                if newline is None:
                    end = length
                    break
                line_end = end + newline.start()
                end += newline.end()
                if re.search(r"\\[ \t\v\f]*$", source[index:line_end]) is None:
                    end = line_end
                    break
            if comment_ranges is not None:
                comment_ranges.append((index, end))
            erase(index, end)
            index = end
            continue
        if source.startswith("/*", index):
            end = source.find("*/", index + 2)
            end = length if end < 0 else end + 2
            if comment_ranges is not None:
                comment_ranges.append((index, end))
            erase(index, end)
            index = end
            continue
        raw = _RAW_STRING_START.match(source, index) if source[index] == "R" else None
        if raw is not None:
            terminator = ")" + raw.group(1) + '"'
            end = source.find(terminator, raw.end())
            end = length if end < 0 else end + len(terminator)
            erase(index, end)
            index = end
            continue
        # A numeric separator must belong to a token starting with a digit;
        # the prefix of L'x' or u8'x' does not make its quote a separator.
        separator = False
        if (source[index] == "'" and index > 0 and index + 1 < length
                and source[index - 1].isalnum() and source[index + 1].isalnum()):
            first = index - 1
            while first > 0 and (source[first - 1].isalnum() or source[first - 1] in "_.'"):
                first -= 1
            separator = source[first].isdigit()
        if source[index] in ('"', "'") and not separator:
            quote = source[index]
            end = index + 1
            while end < length:
                if source[end] == "\\":
                    end += 2
                    continue
                end += 1
                if source[end - 1] == quote:
                    break
            erase(index, min(end, length))
            index = end
            continue
        index += 1
    return "".join(result)


def canonicalize_public_type_aliases(source: str) -> str:
    """Expand public aliases in code, preserving all comments and literals.

    Never expand bare aliases or aliases qualified by another namespace: their
    lookup depends on the caller's scope. Explicit template arguments are retained;
    this function does not treat deduction or conversions as semantic no-ops.
    """

    code = erase_non_code(source)
    pattern = re.compile(r"(?<![\w:])(?:::)?luax\s*::\s*(?P<alias>[A-Za-z_]\w*)\b")
    edits: list[tuple[int, int, str]] = []
    for match in pattern.finditer(code):
        replacement = PUBLIC_TYPE_SPELLINGS.get(match.group("alias"))
        if replacement is None:
            continue
        # Keep comments embedded in a qualified spelling, as well as whitespace.
        namespace_start = match.start()
        if code.startswith("::", namespace_start):
            namespace_start += 2
        name_start = match.start("alias")
        if replacement.startswith("std::"):
            edits.append((namespace_start, namespace_start + 4, "std"))
            edits.append((name_start, match.end(), replacement.removeprefix("std::")))
        else:
            # Scalar and pointer aliases have no namespace in their canonical type.
            # Comments embedded between the tokens remain part of source identity.
            first = namespace_start + 4
            gap = source[first:name_start]
            masked_gap = code[first:name_start]
            comments = "".join(char for char, visible in zip(gap, masked_gap)
                               if visible.isspace() or char != visible)
            edits.append((match.start(), match.end(), replacement + comments))
    parts: list[str] = []
    previous = 0
    for first, last, replacement in edits:
        parts.extend((source[previous:first], replacement))
        previous = last
    parts.append(source[previous:])
    return "".join(parts)


def canonical_type_code(source: str) -> str:
    """Return code suitable for spelling-based ownership scans."""

    code = erase_non_code(canonicalize_public_type_aliases(source))
    return re.sub(r"\s*::\s*", "::", code)
