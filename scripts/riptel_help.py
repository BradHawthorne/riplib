"""Offline, read-only reader for the three help files in the RIPtel 3.1 kit.

The guide in this kit uses uncompressed 4 KiB WinHelp blocks and no phrase
file. Follow the linked record chain, excluding block headers when a record
spans a boundary. Read the other files as indexed string resources. No
external viewer, embedded instructions or content from user settings.
"""

import argparse
import hashlib
from html import escape
from html.parser import HTMLParser
from tempfile import TemporaryDirectory
from pathlib import Path
import re
import struct
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def section(data, name):
    i = data.index(b"|" + name + b"\0", 0, 1600)
    x = struct.unpack_from("<I", data, i + len(name) + 2)[0]
    length, used, flag = struct.unpack_from("<IIB", data, x)
    require(
        used + 9 <= length and x + 9 + used <= len(data), "Truncated WinHelp section"
    )
    return data[x + 9 : x + 9 + used]


def topics(d):
    offset = 12
    prev = 0xFFFFFFFF
    topic = []
    out = []
    seen = set()
    while offset != 0xFFFFFFFF:
        require(offset not in seen, "Loop in topic links")
        seen.add(offset)
        page, pos = divmod(offset, 0x4000)
        require(
            12 <= pos < 4096 and page * 4096 + pos < len(d), "Invalid topic address"
        )
        start = page * 4096 + pos
        packet = d[start : (page + 1) * 4096]
        while len(packet) < 21:
            page += 1
            packet += d[page * 4096 + 12 : (page + 1) * 4096]
            require(page * 4096 < len(d), "Truncated topic block")
        n, t, back, nxt, h, typ = struct.unpack_from("<IIIIIB", packet)
        require(
            back == prev and 21 <= h <= n < 80000 and n - h == t,
            f"Invalid link or compressed topic at {offset:#x}",
        )
        while len(packet) < n:
            page += 1
            packet += d[page * 4096 + 12 : (page + 1) * 4096]
            require(page * 4096 < len(d), "Truncated topic block")
        body = packet[h:n].decode("cp1252", errors="strict")
        if typ == 2:
            require(
                not body.partition("\0")[2].strip("\0"), "Unexpected title metadata"
            )
            topic = [body.split("\0")[0]]
            out.append(topic)
        else:
            require(topic and typ in (32, 35), f"Unknown WinHelp record {typ}")
            line = body.strip("\0")
            if line:
                topic.append(line)
        prev, offset = offset, nxt
    return out, len(seen)


def resources(data):
    if not data.startswith(b"\x04 RIPscrip Help File Resource "):
        raise ValueError("Unknown resource file")
    count = struct.unpack_from("<H", data, 34)[0]
    offsets = struct.unpack_from(f"<{count}I", data, 100)
    if (
        count < 2
        or offsets[0] != 100 + 4 * count
        or offsets[-1] != len(data)
        or list(offsets) != sorted(offsets)
    ):
        raise ValueError("Invalid string offsets")
    out = []
    first = 0
    for i, (a, b) in enumerate(zip(offsets, offsets[1:])):
        if a == b:
            continue
        if data[b - 1] or b"\0" in data[a : b - 1]:
            raise ValueError("Unexpected string boundary")
        value = data[a : b - 1].decode("cp1252").replace("\x01", "␁")
        out.append((first, i, a, value.replace("\r\n", "\n").replace("\r", "\n")))
        first = i + 1
    return out


def clean(s):
    s = re.sub(r"(?<=[a-z]\.)\0(?=[A-Z])", "\n", s)
    s = (
        s.replace("\0", "")
        .replace("\f", "\n")
        .replace("\n\r", "\n")
        .replace("\r\n", "\n")
    )
    return re.sub(r"[ \t]+\n", "\n", s).strip()


def table_fields(i, j, s):
    # These indexes describe the RIPtel 3.1 guide, not arbitrary WinHelp.
    pairs = {
        27: (2, 3, 4, 6),
        42: (2,),
        130: (4, 5, 8, 9),
        131: (3,),
        132: (2,),
        133: (2,),
        136: (7,),
        137: (*range(7, 14), *range(16, 22)),
        138: (2,),
        141: (4, 13),
        142: (2, 4, 6, 7),
    }
    if j in pairs.get(i, ()):
        fields = re.split(r"\0{2,}", s)
        if len(fields) % 2:
            fields[:1] = fields[0].split("\0")
    elif i == 150 and j in (3, 4, 6):
        fields = re.split(r"\0+", s)
    else:
        return None
    require(not len(fields) % 2, f"Invalid table in topic {i}, paragraph {j}")
    return list(map(clean, fields))


def normalized(s):
    return re.sub(r"[\s\0]+", "", s)


class ArchiveCheck(HTMLParser):
    """Read the output as HTML, ignoring our own navigation, labels and notes."""

    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = set()
        self.guide = []
        self.values = []
        self.collect = None
        self.skip = False
        self.guide_page = False

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if "id" in a:
            require(a["id"] not in self.ids, "Duplicate HTML ID")
            self.ids.add(a["id"])
        if tag == "a":
            require(a["href"].startswith("#"), "Non-local link")
            self.links.add(a["href"][1:])
        if tag == "article":
            self.guide_page = a["data-book"] == "0"
        if tag == "h2" and self.guide_page:
            self.guide.append([])
            self.collect = self.guide[-1]
        if tag == "td" and a.get("class") == "value":
            self.values.append([])
            self.collect = self.values[-1]
        if tag == "summary":
            self.skip = True

    def handle_endtag(self, tag):
        if tag == "summary":
            self.skip = False
        if tag == "article" or (tag == "td" and not self.guide_page):
            self.collect = None

    def handle_data(self, data):
        if self.collect is not None and not self.skip:
            self.collect.append(data)


def verify(content, guide, strings, messages):
    check = ArchiveCheck()
    check.feed(content)
    check.close()
    require(check.links <= check.ids, "Missing jump target")
    require(len(check.guide) == len(guide), "Missing or extra topic")
    for (title, *lines), rendered in zip(guide, check.guide):
        if normalized(title) == normalized(lines[0]):
            lines = lines[1:]
        require(
            normalized("".join(rendered)) == normalized(title + "".join(lines)),
            f"Guide mismatch in {title}",
        )
    require(
        ["".join(row) for row in check.values]
        == [v for _, _, _, v in strings + messages],
        "Changed resource string",
    )


def convert(install, dest, archive=False):
    names = ["RIPTEL.HLP", "RIPSCRIP.HLP", "MESSAGES.HLP"]
    src = [(install / n).read_bytes() for n in names]
    require(src[0][:4] == b"\x3f\x5f\x03\x00", "Expected RIPTEL.HLP in WinHelp format")
    guide, records = topics(section(src[0], b"TOPIC"))
    require(
        len(guide) == 156 and records == 1260 and guide[-1] == [""],
        "Unexpected guide layout",
    )
    guide.pop()
    strings, messages = map(resources, src[1:])
    require(len(strings) == 1091 and len(messages) == 178, "Unexpected resource layout")
    dest.mkdir(exist_ok=True, parents=True)
    out = []
    links = []
    txt = [[], [], []]
    titles = {}
    for i, t in enumerate(guide):
        titles.setdefault(t[0].casefold(), i)
    # The file has two pairs of duplicate titles. Retain distinct links and IDs.
    require(
        guide[27][0] == "Keyboard Guide for RIPtel"
        and guide[137][0] == "Text Variables",
        "Unsupported guide topic order",
    )
    hashes = [hashlib.sha256(d).hexdigest() for d in src]

    def page(book, ident, name, paragraphs, plain, subtitle=""):
        head = escape(name)
        body_html = "\n".join(paragraphs)
        display = subtitle or names[book]
        out.append(
            f'<article id="{ident}" data-book="{book}"><div class="eyebrow">{escape(display)}</div>'
            f'<h2><a href="#{ident}">{head}</a></h2>{body_html}</article>'
        )
        label = head
        if not book and sum(t[0] == name for t in guide) > 1:
            label += f" · {int(ident.split('-')[-1]) + 1:03d}"
        links.append(f'<a data-book="{book}" href="#{ident}">{label}</a>')
        txt[book].append(
            f"{name}\n" + "─" * min(72, len(name)) + "\n\n" + "\n\n".join(plain)
        )

    for i, (title, *lines) in enumerate(guide):
        html, plain = [], []
        for j, s in enumerate(lines):
            if not j and normalized(s) == normalized(title):
                continue
            if i == 75 and s.startswith("Ascending"):
                # Three four-column examples and two two-column examples.
                groups = re.split(
                    r"\0{2,}",
                    s.replace("Ascending\0Descending", "Ascending\0\0Descending"),
                    maxsplit=6 if j in (11, 14, 17) else 4,
                )
                half = (len(groups) - 3) // 2
                columns = 2 * half
                data = groups[-1].split("\0")
                if j == 11:
                    data = data[:12] + data[12:15] + [""] + data[15:] + [""]
                require(len(data) % columns == 0, "Invalid sort table")
                rows = [groups[2:-1]] + [
                    data[k : k + columns] for k in range(0, len(data), columns)
                ]
                header = "".join(
                    f'<th scope="colgroup" colspan="{half}">{escape(x)}</th>'
                    for x in groups[:2]
                )
                body = "".join(
                    "<tr>" + "".join(f"<td>{escape(x)}</td>" for x in row) + "</tr>"
                    for row in rows
                )
                html.append(f'<table class="sort"><tr>{header}</tr>{body}</table>')
                plain.append(
                    "\n".join("    ".join(row).rstrip() for row in [groups[:2]] + rows)
                )
                continue
            fields = table_fields(i, j, s)
            if fields:
                pairs = list(zip(fields[::2], fields[1::2]))
                rows = "".join(
                    f'<tr><th scope="row">{escape(a)}</th><td>{escape(b)}</td></tr>'
                    for a, b in pairs
                )
                if (
                    html
                    and html[-1].endswith("</table>")
                    and 'class="pairs"' in html[-1]
                ):
                    html[-1] = html[-1][:-8] + rows + "</table>"
                else:
                    html.append('<table class="pairs">' + rows + "</table>")
                plain.append("\n".join(a + "    " + b for a, b in pairs))
                continue
            # A single record in the local guide ends with a detached
            # fragment after a long run of padding. Keep it in a note.
            main, pad, fragment = s.partition("\0" * 79)
            if pad:
                require(i == 0 and j == 3, "Unexpected guide padding")
                s = main
            if (i, j) in ((4, 2), (140, 5), (141, 15)):
                parts = s.split("\0")
            else:
                if (i, j) == (59, 13):
                    s = s.replace("use.If", "use.\nIf")
                s = s.replace("·\0\0", "· ")
                parts = [clean(u) for u in re.split(r"\0{2,}", s) if clean(u)]
            if not parts:
                continue
            plain.append("\n".join(parts))

            def link(u):
                k = titles.get(u.casefold())
                if k is not None and k != i:
                    return f'<a href="#topic-{k}">{escape(u)}</a>'
                return escape(u).replace("\n", "<br>")

            if len(parts) > 1:
                html.append("<p>" + "<br>".join(link(p) for p in parts) + "</p>")
            else:
                u = parts[0]
                sub = (
                    len(u) < 66
                    and not u.endswith((".", ",", "!", ":"))
                    or (
                        i == 151
                        and j > 1
                        and len(u) < 105
                        and u != "See the previous question."
                    )
                )
                tag = "pre" if u.startswith(("$", "((")) else "h3" if sub else "p"
                html.append(f"<{tag}>{link(u)}</{tag}>")
            if pad:
                plain.append("[Source fragment after 79 padding bytes]\n" + fragment)
                html.append(
                    "<details><summary>Source fragment after 79 padding bytes</summary>"
                    + escape(fragment)
                    + "</details>"
                )
        # Check the conversion never drops any non-whitespace body characters.
        expected = "".join(
            lines[1:] if normalized(lines[0]) == normalized(title) else lines
        )
        require(
            normalized("".join(plain)).replace(
                "[Sourcefragmentafter79paddingbytes]", ""
            )
            == normalized(expected),
            title,
        )
        page(
            0,
            f"topic-{i}",
            title,
            html,
            plain,
            f"RIPtel   /   User’s guide   /   {i + 1:03d}",
        )

    for book, table, number in [(1, strings, 40), (2, messages, 20)]:
        for pos in range(0, len(table), number):
            chunk = table[pos : pos + number]
            start, end = chunk[0][0], chunk[-1][1]
            heading = (
                "Terminal messages"
                if book == 2
                else (
                    "Diagnostics"
                    if end < 800
                    else "Function names"
                    if start >= 889
                    else "Commands and diagnostics"
                )
            )
            if book == 1 and start >= 992 and end < 1170:
                heading = "Text variables and helpers"
            title = f"{heading}  {start:03d}–{end:03d}"
            rows, plain = [], []
            for a, b, offset, v in chunk:
                n = str(a) if a == b else f"{a}–{b}"
                ref = f"{names[book][:-4].lower()}-{a}"
                # Keep trailing spaces in the rendered string even in source trees
                # where editors strip whitespace at line boundaries.
                value = re.sub(r" (?= *\n)", "&#32;", escape(v))
                rows.append(
                    f'<tr id="{ref}"><td><a href="#{ref}">{n}</a><small>0x{offset:04X}</small></td>'
                    f'<td class="value">{value}</td></tr>'
                )
                plain.append(f"[{n}   0x{offset:04X}]\n{v.rstrip()}")
            page(
                book,
                f"group-{book}-{pos}",
                title,
                [
                    '<table class="resources"><thead><tr><th>Index</th><th>Original text</th></tr></thead><tbody>',
                    *rows,
                    "</tbody></table>",
                ],
                plain,
                names[book] + "   /   Indexed strings",
            )
    paths = []
    for i, n in enumerate(names):
        path = dest / (n[:-4] + ".txt")
        intro = (
            "155 titled topics in file order. Layout reconstructed from WinHelp text."
            if i == 0
            else (
                "Zero-based index and file offset. Ranges share the same text. ␁ represents byte 01."
            )
        )
        path.write_text(
            f"{n}   /   RIPtel 3.1\nCopyright © 1996–97 TeleGrafix Communications, Inc. All rights reserved.\n{intro}\nSHA-256   {hashes[i]}\n\n"
            + re.sub(r"[ \t]+$", "", "\n\n\n".join(txt[i]), flags=re.MULTILINE)
            + "\n",
            encoding="utf8",
            newline="\n",
        )
        paths.append(path)
    template = Path(__file__).with_name("riptel_help.html").read_text(encoding="utf8")
    content = template.replace("<!--NAV-->", "\n".join(links)).replace(
        "<!--PAGES-->", "\n".join(out)
    )
    require(
        "\x00" not in content and "\ufffd" not in content,
        "Unsupported control or replacement character",
    )
    verify(content, guide, strings, messages)
    path = dest / "RIPtel-Help.html"
    path.write_text(content, encoding="utf8", newline="\n")
    paths.append(path)
    if archive:
        with ZipFile(dest / "RIPtel-Help.zip", "w", compression=ZIP_DEFLATED) as z:
            for path in paths:
                z.write(path, path.name)
    print("155 topics, 1091 driver strings, 178 message strings. Complete.", dest)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("install", type=Path)
    cli.add_argument("--out", type=Path, default=ROOT / "build" / "riptel-help")
    cli.add_argument(
        "--check",
        action="store_true",
        help="rebuild in a temporary directory and compare with the documentation",
    )
    args = cli.parse_args()
    try:
        if args.check:
            with TemporaryDirectory() as temp:
                convert(args.install, Path(temp))
                for file in Path(temp).iterdir():
                    actual = ROOT / "docs" / "riptel-help" / file.name
                    require(
                        actual.read_text(encoding="utf8")
                        == file.read_text(encoding="utf8"),
                        f"Archive mismatch in {actual.name}",
                    )
                print(
                    "PASS. All four documentation files match the supplied help files."
                )
        else:
            convert(args.install, args.out, archive=True)
    except (OSError, ValueError, struct.error) as exc:
        cli.error(str(exc))
