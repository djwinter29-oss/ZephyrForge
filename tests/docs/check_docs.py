"""Check documentation ownership and repository links without network access."""

from collections import Counter
import html
import re
import sys
import unicodedata
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[2]
GITHUB_MAIN = re.compile(r"/djwinter29-oss/ZephyrForge/(?:blob|tree)/main/(.+)")
LINK = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)")


def heading_anchors(markdown: str) -> set[str]:
    """Return GitHub-style anchors for Markdown headings, including duplicate suffixes."""
    anchors: set[str] = set()
    counts: dict[str, int] = {}
    in_fence = False
    fence_marker = ""
    for line in markdown.splitlines():
        fence = re.match(r"^\s{0,3}(```+|~~~+)", line)
        if fence:
            marker = fence.group(1)[0]
            if not in_fence:
                in_fence = True
                fence_marker = marker
            elif marker == fence_marker:
                in_fence = False
            continue
        if in_fence:
            continue
        heading = re.match(r"^\s{0,3}#{1,6}\s+(.+?)\s*#*\s*$", line)
        if not heading:
            continue
        text = heading.group(1)
        text = re.sub(r"!\[([^]]*)\]\([^)]*\)", r"\1", text)
        text = re.sub(r"\[([^]]+)\]\([^)]*\)", r"\1", text)
        text = re.sub(r"`([^`]*)`", r"\1", text)
        text = re.sub(r"<[^>]*>", "", text)
        text = unicodedata.normalize("NFC", html.unescape(text)).lower()
        slug = "".join(
            "-"
            if character.isspace()
            else character
            for character in text
            if character in "-_" or character.isspace() or unicodedata.category(character)[0] in "LN"
        ).strip("-")
        duplicate = counts.get(slug, 0)
        counts[slug] = duplicate + 1
        anchors.add(slug if duplicate == 0 else f"{slug}-{duplicate}")
    return anchors


def destination_for(source: Path, target: str) -> Path | None:
    url = urlsplit(target)
    if url.netloc == "github.com" and (match := GITHUB_MAIN.fullmatch(url.path)):
        return ROOT / unquote(match.group(1))
    if url.scheme or url.netloc:
        return None
    return source.parent / unquote(url.path) if url.path else source


def link_failure(source: Path, target: str) -> str | None:
    """Return a diagnostic when a repository target or its heading anchor is missing."""
    destination = destination_for(source, target)
    if destination is None:
        return None
    url = urlsplit(target)
    if not destination.exists():
        return f"{source}: missing {target}"
    if url.fragment and destination.is_file() and unquote(url.fragment) not in heading_anchors(
        destination.read_text(encoding="utf-8")
    ):
        return f"{source}: missing fragment {target}"
    return None


def ownership_failures(ownership: Path, topics: list[Path]) -> list[str]:
    rows = ownership.read_text(encoding="utf-8").splitlines()
    if "## Documentation ownership" in rows:
        rows = rows[rows.index("## Documentation ownership") + 1:]
    owners = Counter(
        destination.resolve()
        for row in rows if row.startswith("|") and row.count("|") >= 3
        for target in LINK.findall(row.split("|", 3)[2])
        if (destination := destination_for(ownership, target)) is not None
    )
    return [
        f"{topic}: expected one ownership entry, found {owners[topic]}"
        for topic in topics if owners[topic] != 1
    ]


def main() -> int:
    root = ROOT
    docs = root / "docs"
    ownership = docs / "README.md"
    records = docs / "validation" / "records"
    topics = [
        page for page in docs.rglob("*.md")
        if page != ownership and records not in page.parents
    ]
    topics.extend((root / "host").rglob("README.md"))
    topics.append(root / "patches" / "zephyr" / "README.md")
    failures = ownership_failures(ownership, topics)
    count = 0
    files = [root / "README.md", root / "CONTRIBUTING.md", root / "SECURITY.md"]
    files.extend([ownership, *topics, *records.rglob("*.md")])
    for file in files:
        for target in LINK.findall(file.read_text(encoding="utf-8")):
            failure = link_failure(file, target)
            if failure:
                failures.append(failure.removeprefix(f"{root}/") if failure.startswith(f"{root}/") else failure)
            elif destination_for(file, target) is not None:
                count += 1
    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1
    print(f"PASS: {count} repository links; {len(topics)} topics with one owner each")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
