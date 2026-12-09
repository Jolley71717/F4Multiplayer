"""Reads values as TLC prints them (PrintT, a trace's states): numbers, strings, TRUE/FALSE, model values, sequences
<<...>>, sets {...}, records [a |-> ...] and functions (a :> x @@ b :> y). Standard library only.

    value, end = parse(text, start)   # one value from text[start:], and where it ended
    values = find_all(text, "VECTOR") # every <<"VECTOR", v>> printed in text: [v, ...]

Records and functions come back as dicts (a function's keys are its domain's values), sequences as lists, sets as
frozensets of hashable values (a set of records as a frozenset of Frozen dicts), model values as ModelValue.
"""

import re


class ModelValue(str):
    """A model value (p1, NoP): a str, so it compares and hashes as its name."""

    def __repr__(self):
        return f"ModelValue({str(self)!r})"


class Frozen(dict):
    """A dict that can go in a set (a record or a function inside a set)."""

    def __hash__(self):
        return hash(tuple(sorted((repr(k), repr(v)) for k, v in self.items())))


_TOKEN = re.compile(r"""\s*(?:
    (?P<str>"(?:[^"\\]|\\.)*")
  | (?P<num>-?\d+)
  | (?P<sym><<|>>|\|->|:>|@@|[\[\]{}(),])
  | (?P<id>[A-Za-z_][A-Za-z0-9_]*)
)""", re.VERBOSE)


class ParseError(ValueError):
    pass


def _tokens(text, pos):
    while True:
        m = _TOKEN.match(text, pos)
        if not m or m.end() == pos:
            rest = text[pos:].lstrip()
            if not rest:
                return
            raise ParseError(f"unexpected text at {pos}: {text[pos:pos + 40]!r}")
        pos = m.end()
        kind = m.lastgroup
        yield kind, m.group(kind), pos


class _Reader:
    def __init__(self, text, pos):
        self.text = text
        self.gen = _tokens(text, pos)
        self.peeked = None
        self.end = pos

    def peek(self):
        if self.peeked is None:
            self.peeked = next(self.gen, None)
        return self.peeked

    def take(self, want=None):
        tok = self.peek()
        if tok is None:
            raise ParseError("unexpected end of text")
        self.peeked = None
        if want is not None and tok[1] != want:
            raise ParseError(f"expected {want!r}, got {tok[1]!r} at {tok[2]}")
        self.end = tok[2]
        return tok

    def value(self):
        kind, text, _ = self.take()
        if kind == "str":
            return bytes(text[1:-1], "utf-8").decode("unicode_escape")
        if kind == "num":
            return int(text)
        if kind == "id":
            if text == "TRUE":
                return True
            if text == "FALSE":
                return False
            return ModelValue(text)
        if text == "<<":
            return self.items(">>", list)
        if text == "{":
            return frozenset(self.items("}", list))
        if text == "[":
            out = Frozen()
            if self.peek()[1] == "]":
                self.take("]")
                return out
            while True:
                _, key, _ = self.take()
                self.take("|->")
                out[key] = self.value()
                if self.take()[1] == "]":
                    return out
        if text == "(":
            # a function: a :> x @@ b :> y, or a parenthesised value
            first = self.value()
            if self.peek()[1] != ":>":
                self.take(")")
                return first
            out = Frozen()
            key = first
            while True:
                self.take(":>")
                out[_hashable(key)] = self.value()
                sep = self.take()[1]
                if sep == ")":
                    return out
                if sep != "@@":
                    raise ParseError(f"expected @@ or ), got {sep!r}")
                key = self.value()
        raise ParseError(f"unexpected {text!r}")

    def items(self, close, kind):
        out = []
        if self.peek()[1] == close:
            self.take(close)
            return kind(out)
        while True:
            out.append(_hashable(self.value()))
            sep = self.take()[1]
            if sep == close:
                return kind(out)
            if sep != ",":
                raise ParseError(f"expected , or {close}, got {sep!r}")


def _hashable(v):
    if isinstance(v, list):
        return tuple(v)
    return v


def parse(text, start=0):
    """One value from text[start:]: (value, end)."""
    r = _Reader(text, start)
    v = r.value()
    return v, r.end


def find_all(text, tag):
    """The values v of every <<"tag", v>> printed in text, in order."""
    out = []
    pattern = re.compile(r'<<\s*"' + re.escape(tag) + r'"\s*,')
    for m in pattern.finditer(text):
        pair, _ = parse(text, m.start())
        out.append(pair[1])
    return out
