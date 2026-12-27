#!/usr/bin/env python3
# --==:: N Language. ::==--
# Module: N -> Standard -> export_txt

"""Export the Neru standards as paginated UTF-8 text for an 80×25 display."""

import re
import unicodedata
from dataclasses import dataclass, field
from itertools import zip_longest
from pathlib import Path

WIDTH = 80
HEIGHT = 25
BODY = HEIGHT - 2  # Running title and horizontal rule
CONTENTS = ("Содержание", "Contents")


def columns(char):
    if unicodedata.combining(char):
        return 0
    return 2 if unicodedata.east_asian_width(char) in {"W", "F"} else 1


def width(text):
    return sum(map(columns, text))


def wrap(line, limit=WIDTH):
    """Wrap on word boundaries, splitting only words wider than a line."""
    row = ""
    used = 0
    for spaces, word in re.findall(r"(\s*)(\S+)", line.expandtabs(4)):
        if row and used + len(spaces) + width(word) > limit:
            yield row.rstrip()
            row, used, spaces = "", 0, ""
        for char in spaces + word:
            size = columns(char)
            if used + size > limit:
                yield row.rstrip()
                row, used = "", 0
            row += char
            used += size
    yield row.rstrip()


def plain(text):
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)
    return re.sub(r"`([^`]*)`|\*\*", lambda m: m[1] or "", text).replace(r"\|", "|")


@dataclass
class Block:
    lines: list[str]
    gap: bool = True
    repeat: list[str] = field(default_factory=list)


@dataclass
class Section:
    level: int
    title: str
    blocks: list[Block] = field(default_factory=list)
    page: int = 0


def table_blocks(lines):
    rows = []
    for line in lines:
        if not re.fullmatch(r"\|[\s:|-]+\|", line):
            cells = re.split(r"(?<!\\)\|", line[1:-1])
            rows.append([plain(cell.strip()) for cell in cells])
    if not rows:
        return
    sizes = [max(map(width, cells)) for cells in zip(*rows, strict=True)]
    available = WIDTH - 3 * (len(sizes) - 1)
    while sum(sizes) > available:
        sizes[sizes.index(max(sizes))] -= 1

    def format_row(row):
        cells = [wrap(cell, size) for cell, size in zip(row, sizes)]
        for parts in zip_longest(*cells, fillvalue=""):
            padded = [part + " " * (size - width(part)) for part, size in zip(parts, sizes)]
            yield " | ".join(padded).rstrip()

    header = list(format_row(rows[0]))
    header.append("-+-".join("-" * size for size in sizes))
    if len(header) >= BODY:
        raise ValueError("Table header cannot fit above a row on one page")
    data = [list(format_row(row)) for row in rows[1:]]
    # Leave room for a two-line heading and the gap before a short table.
    if len(header) + sum(map(len, data)) <= BODY - 3:
        yield Block(header + [line for row in data for line in row])
        return
    for index, row in enumerate(data):
        yield Block(row, gap=index == 0, repeat=header)


def code_blocks(lines):
    rows = [row for line in lines for row in wrap(line)]
    if len(rows) <= BODY:
        yield Block(rows)
        return
    # Prefer page breaks between functions.
    start = 0
    for i, row in enumerate(rows):
        if not row and i + 1 < len(rows) and not rows[i + 1].startswith(" "):
            if i > start:
                yield Block(rows[start:i])
            start = i + 1
    if start < len(rows):
        yield Block(rows[start:])


def parse(markdown):
    sections = []
    lines = markdown.splitlines()
    i = 0
    gap = False
    while i < len(lines):
        line = lines[i]
        i += 1
        if not line.strip():
            gap = True
            continue
        if re.fullmatch(r'<a id="[^"]+"></a>', line):
            continue
        heading = re.match(r"^(#{1,6}) (.+)$", line)
        if heading:
            sections.append(Section(len(heading[1]), plain(heading[2])))
            gap = True
            continue
        if not sections:
            sections.append(Section(0, ""))
        section = sections[-1]
        if section.level == 1 and re.fullmatch(r"\[[^\]]+\]\(N\d+-[^)]+\.md\)", line):
            continue
        if line.startswith("```"):
            start = i
            while i < len(lines) and not lines[i].startswith("```"):
                i += 1
            section.blocks.extend(code_blocks(lines[start:i]))
            i += 1
        elif section.title in CONTENTS:
            continue
        elif line.startswith("|") and line.endswith("|"):
            start = i - 1
            while i < len(lines) and lines[i].startswith("|") and lines[i].endswith("|"):
                i += 1
            section.blocks.extend(table_blocks(lines[start:i]))
        else:
            line = plain(line)
            marker = re.match(r"^\s*(?:[-*]|\d+\.) +", line)
            prefix = marker[0] if marker else ""
            rows = list(wrap(line[len(prefix) :], WIDTH - width(prefix)))
            rows[0] = prefix + rows[0]
            for j in range(1, len(rows)):
                rows[j] = " " * width(prefix) + rows[j]
            section.blocks.append(Block(rows, gap))
        gap = False
    return sections


def contents(sections):
    for section in sections:
        if not section.title:
            continue
        indent = "  " * (section.level - 1)
        # Page numbers must take up the same space on both passes.
        rows = [indent + row for row in wrap(section.title, WIDTH - len(indent) - 8)]
        number = str(section.page)
        rows[-1] += "." * (WIDTH - width(rows[-1]) - len(number)) + number
        yield Block(rows, gap=False)


def paginate(sections):
    pages = []
    body = []
    chapter = ""
    for section in sections:
        is_contents = section.title in CONTENTS
        if section.level <= 2:
            chapter = section.title
        label = (chapter, section.title)
        blocks = list(contents(sections)) if is_contents else section.blocks
        heading = list(wrap(section.title)) if section.title else []
        if heading:
            rule = "=" if section.level <= 2 else "-"
            heading.append(rule * width(heading[-1]))
        # Keep a heading with its first paragraph, example or table row.
        needed = len(heading)
        if blocks:
            first = blocks[0]
            needed += 1 + len(first.repeat) + len(first.lines)
        new_chapter = section.level <= 2 and not is_contents
        if not pages or new_chapter or len(body) + 1 + needed > BODY:
            body = []
            pages.append((label, body))
        elif is_contents:
            pages[-1] = (label, body)
        if body:
            body.append("")
        section.page = len(pages)
        body.extend(heading)
        for index, block in enumerate(blocks):
            rows = block.lines
            gap = block.gap or index == 0
            while rows:
                header = block.repeat if gap or not body else []
                space = BODY - len(body) - len(header) - (1 if gap and body else 0)
                fits_fresh_page = len(rows) + len(block.repeat) <= BODY
                follows_heading = index == 0 and len(body) == len(heading)
                if body and len(rows) > space and not follows_heading and (space < 3 or fits_fresh_page):
                    body = []
                    pages.append((label, body))
                    continue
                if gap and body:
                    body.append("")
                body.extend(header)
                if len(rows) == space + 1 and space > 2:
                    space -= 1
                body.extend(rows[:space])
                rows = rows[space:]
                if rows:
                    body = []
                    pages.append((label, body))
    return pages


def render(markdown):
    sections = parse(markdown)
    # The first pass resolves page numbers for the generated index.
    paginate(sections)
    pages = paginate(sections)
    name = next((s.title for s in sections if s.level == 1), "")
    page_label = "Стр." if any(s.title == "Содержание" for s in sections) else "Page"
    output = []
    for number, ((chapter, section), body) in enumerate(pages, 1):
        counter = f"{page_label} {number}/{len(pages)}"
        room = WIDTH - len(counter) - 2
        label = section
        for parent in (chapter, name):
            candidate = f"{parent} / {label}"
            if parent and parent != section and width(candidate) <= room:
                label = candidate
        if width(label) > room:
            label = next(wrap(label, room - 1)) + "…"
        title = label + " " * (WIDTH - width(label) - len(counter)) + counter
        rows = [title, "─" * WIDTH, *body]
        rows.extend([""] * (HEIGHT - len(rows)))
        output.append("\n".join(rows))
    return "\n\f\n".join(output) + "\n"


def main():
    standard = Path(__file__).resolve().parent
    output = standard / "txt"
    output.mkdir(exist_ok=True)
    for source in sorted(standard.glob("N*-*.md")):
        destination = output / source.with_suffix(".txt").name
        destination.write_text(render(source.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
