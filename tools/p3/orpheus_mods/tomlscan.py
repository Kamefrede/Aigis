"""TOML with line numbers: tomllib parses (the full TOML 1.0 grammar, duplicate keys refused), a small scanner finds the line of every
`[table]` header and `key = value` line, so every message can name the file and the line."""
import re

try:
    import tomllib
except ImportError:  # Python < 3.11
    tomllib = None

BARE = re.compile(r"[A-Za-z0-9_-]+")


class TomlError(Exception):
    def __init__(self, message, line):
        super().__init__(message)
        self.message = message
        self.line = line


def parse_key(text, i=0):
    """a dotted TOML key starting at text[i]: (list of parts, end index) or (None, i)"""
    parts = []
    n = len(text)
    while True:
        while i < n and text[i] in " \t":
            i += 1
        if i < n and text[i] == '"':
            j = i + 1
            buf = []
            while j < n and text[j] != '"':
                if text[j] == "\\" and j + 1 < n:
                    buf.append(text[j + 1])
                    j += 2
                    continue
                buf.append(text[j])
                j += 1
            if j >= n:
                return None, i
            parts.append("".join(buf))
            i = j + 1
        elif i < n and text[i] == "'":
            j = text.find("'", i + 1)
            if j < 0:
                return None, i
            parts.append(text[i + 1:j])
            i = j + 1
        else:
            m = BARE.match(text, i)
            if not m:
                return (parts or None), i
            parts.append(m.group(0))
            i = m.end()
        while i < n and text[i] in " \t":
            i += 1
        if i < n and text[i] == ".":
            i += 1
            continue
        return parts, i


def load(data):
    """(value tree, lines) where lines maps a key path tuple to its 1-based line; raises TomlError"""
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as e:
        line = data[:e.start].count(b"\n") + 1
        raise TomlError("the file is not UTF-8 text (save it as UTF-8)", line)
    if tomllib is None:
        raise TomlError("orpheus-mods needs Python 3.11 or newer (it reads TOML with tomllib)", 0)
    try:
        tree = tomllib.loads(text)
    except tomllib.TOMLDecodeError as e:
        msg = str(e)
        m = re.search(r"\(at line (\d+), column (\d+)\)", msg)
        line = int(m.group(1)) if m else 0
        msg = re.sub(r"\s*\(at line \d+, column \d+\)", "", msg)
        if m is None:
            m2 = re.search(r"at line (\d+)", msg)
            line = int(m2.group(1)) if m2 else 0
        if "overwrite" in msg:
            msg += " (a field can't be both  Power = 45  and  Power.add = 5  in one section: write the set as  Power.set = 45)"
        raise TomlError("this isn't valid TOML: %s" % msg, line)
    lines = {}
    table = ()
    in_multiline = None
    for no, raw in enumerate(text.split("\n"), 1):
        s = raw.strip()
        if in_multiline:
            if in_multiline in s:
                in_multiline = None
            continue
        if not s or s.startswith("#"):
            continue
        if s.startswith("[["):
            parts, _ = parse_key(s, 2)
            if parts:
                table = tuple(parts)
                lines.setdefault(table, no)
            continue
        if s.startswith("["):
            parts, _ = parse_key(s, 1)
            if parts:
                table = tuple(parts)
                lines.setdefault(table, no)
            continue
        parts, i = parse_key(s, 0)
        if parts and i < len(s) and s[i] == "=":
            path = table + tuple(parts)
            for k in range(len(table) + 1, len(path) + 1):
                lines.setdefault(path[:k], no)
            rest = s[i + 1:]
            for q in ('"""', "'''"):
                if rest.count(q) == 1:
                    in_multiline = q
    return tree, lines


def line_of(lines, path):
    path = tuple(path)
    while path:
        if path in lines:
            return lines[path]
        path = path[:-1]
    return 0
