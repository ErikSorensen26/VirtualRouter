import re
from collections.abc import MutableMapping
from typing import TypeAlias

_NO_PREFIX_RE = re.compile(r"^no\s+(.*)$")

ConfigValue: TypeAlias = str | bool | list["ConfigValue"] | dict[str, "ConfigValue"]
ConfigDict: TypeAlias = dict[str, ConfigValue]


def _indent_of(line: str) -> int:
    return len(line) - len(line.lstrip(" "))

def _tokenize(line: str) -> tuple[str, str | None, bool]:
    line = line.strip()
    m: re.Match[str] | None = _NO_PREFIX_RE.match(line)
    negated: bool = bool(m)
    if negated:
        line = m.group(1)
    parts: list[str] = line.split(None, 1)
    key: str = parts[0] if parts else ""
    rest: str | None = parts[1] if len(parts) > 1 else None
    return key, rest, negated

def _insert(node: MutableMapping[str, ConfigValue], key: str, value: ConfigValue) -> None:
    # Sets node[key] = value, boxing repeats of the same key into a list.
    if key in node:
        existing: ConfigValue = node[key]
        if isinstance(existing, list):
            existing.append(value)
        else:
            node[key] = [existing, value]
    else:
        node[key] = value


class _Entry(object):
    __slots__: tuple[str, ...] = ("parent", "key", "rest", "indent", "node")

    def __init__(self, parent: ConfigDict, key: str, rest: str | None, indent: int) -> None:
        self.parent: ConfigDict = parent
        self.key: str = key
        self.rest: str | None = rest
        self.indent: int = indent
        self.node: ConfigDict | None = None

    def child_dict(self) -> ConfigDict:
        if self.node is None:
            self.node = {}

            if self.rest is not None:
                # e.g. "interface GigabitEthernet1" -> nest under the
                # argument so it isn't lost once children attach.
                wrapper: ConfigDict = {}
                _insert(wrapper, self.rest, self.node)
                self._replace_in_parent(wrapper)
            else:
                self._replace_in_parent(self.node)
        return self.node

    def _replace_in_parent(self, new_value: ConfigValue) -> None:
        existing = self.parent.get(self.key)
        if isinstance(existing, list):
            # Find the last occurrence that's still a scalar/bool
            # placeholder (the one we just inserted) and swap it in place.
            for i in range(len(existing) - 1, -1, -1):
                if existing[i] is not new_value and not isinstance(
                    existing[i], dict
                ):
                    existing[i] = new_value
                    return
        self.parent[self.key] = new_value


def parse_running_config(text: str) -> ConfigDict:
    lines = [
        l for l in text.splitlines()
        if l.strip() and not l.strip().startswith("!")
    ]

    root: ConfigDict = {}

    stack: list[_Entry] = []

    for raw in lines:
        indent: int = _indent_of(raw)
        key: str
        rest: str | None
        negated: bool
        key, rest, negated = _tokenize(raw)

        if not key:
            continue

        while stack and indent <= stack[-1].indent:
            _ = stack.pop()

        parent: ConfigDict = stack[-1].child_dict() if stack else root

        value: ConfigValue = (
            (False if negated else True)
            if rest is None else rest
        )

        _insert(parent, key, value)

        stack.append(_Entry(parent, key, rest, indent))

    return root
