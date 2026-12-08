"""Blaze 3.x TDF: the tagged binary format of every Blaze request and reply.

Each field is a 3-byte tag (four characters, 6 bits each, offset by 0x20), a type byte and a
value. Structs end with a 0 byte. Integers are variable length: the first byte holds a
continuation bit, a sign bit and 6 bits of value, later bytes 7 bits each.

Read with `decode(data)` (a list of Field) and `dump(fields)` for a readable tree; build
replies with the encode_* helpers.

The decoder faces the internet: anything malformed raises ValueError, and the work it does is
bounded by the packet's size (every list or map element takes at least one byte, structs must
end with their 0 byte, nesting stops at MAX_DEPTH, integers at 64 bits).
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

INT, STRING, BLOB, STRUCT, LIST, MAP, UNION, INT_LIST, OBJECT_TYPE, OBJECT_ID, FLOAT = (
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10)
TYPE_NAMES = {INT: "int", STRING: "string", BLOB: "blob", STRUCT: "struct", LIST: "list",
              MAP: "map", UNION: "union", INT_LIST: "int list", OBJECT_TYPE: "object type",
              OBJECT_ID: "object id", FLOAT: "float"}
UNION_UNSET = 0x7F

# Lists of unions. On the wire their element type is STRUCT and each element is the union's
# member byte, then the member struct's fields and its 0 end byte; nothing marks the element as
# a union, so the reader knows these lists by tag. Their elements are (member, fields) tuples
# ((UNION_UNSET, None) when unset), which the encoder writes back the same way.
UNION_LISTS = {"HNET"}  # GameManager: list<NetworkAddress> (host and player addresses)


@dataclass
class Field:
    tag: str
    type: int
    value: Any
    # For lists and maps: the element types; for unions: the active member.
    extra: Any = None


@dataclass
class Packet:
    component: int
    command: int
    error: int
    type: int
    id: int
    body: bytes = b""
    fields: list[Field] = field(default_factory=list)


def decode_tag(raw: bytes) -> str:
    value = int.from_bytes(raw[:3], "big")
    chars = [((value >> shift) & 0x3F) + 0x20 for shift in (18, 12, 6, 0)]
    return "".join(chr(c) for c in chars).rstrip()


def encode_tag(tag: str) -> bytes:
    tag = tag.upper().ljust(4)
    value = 0
    for ch in tag:
        value = (value << 6) | ((ord(ch) - 0x20) & 0x3F)
    return value.to_bytes(3, "big")


MAX_DEPTH = 32       # structs, unions, lists and maps inside each other
MAX_VARINT_BYTES = 10  # 6 + 9 * 7 bits: a 64-bit value and its sign


class Reader:
    def __init__(self, data: bytes, at: int = 0):
        self.data, self.at = data, at
        self.depth = 0

    def byte(self) -> int:
        if self.at >= len(self.data):
            raise ValueError("TDF ends early")
        b = self.data[self.at]
        self.at += 1
        return b

    def count(self) -> int:
        """A list or map length: each element takes at least a byte, so a count larger than
        what is left is malformed (and would otherwise run on and on)."""
        n = self.varint()
        if n < 0 or n > len(self.data) - self.at:
            raise ValueError(f"TDF count {n} with {len(self.data) - self.at} bytes left")
        return n

    def nested(self):
        self.depth += 1
        if self.depth > MAX_DEPTH:
            raise ValueError("TDF nested too deep")
        return self

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.depth -= 1

    def take(self, n: int) -> bytes:
        out = self.data[self.at:self.at + n]
        if len(out) != n:
            raise ValueError("TDF ends early")
        self.at += n
        return out

    def varint(self) -> int:
        b = self.byte()
        negative = bool(b & 0x40)
        value, shift, size = b & 0x3F, 6, 1
        while b & 0x80:
            size += 1
            if size > MAX_VARINT_BYTES:
                raise ValueError("TDF integer too long")
            b = self.byte()
            value |= (b & 0x7F) << shift
            shift += 7
        return -value if negative else value

    def value(self, kind: int, tag: str = "") -> tuple[Any, Any]:
        if kind == INT:
            return self.varint(), None
        if kind == STRING:
            raw = self.take(self.count())
            return raw.rstrip(b"\0").decode("utf-8", "replace"), None
        if kind == BLOB:
            return self.take(self.count()), None
        if kind == STRUCT:
            with self.nested():
                return self.fields(), None
        if kind == LIST:
            element = self.byte()
            count = self.count()
            with self.nested():
                if element == STRUCT and tag in UNION_LISTS:
                    return [self.union_element() for _ in range(count)], element
                return [self.value(element)[0] for _ in range(count)], element
        if kind == MAP:
            key_type, value_type = self.byte(), self.byte()
            count = self.count()
            items = []
            with self.nested():
                for _ in range(count):
                    k = self.value(key_type)[0]
                    items.append((k, self.value(value_type)[0]))
            return items, (key_type, value_type)
        if kind == UNION:
            member = self.byte()
            if member == UNION_UNSET:
                return None, member
            with self.nested():
                return self.field(), member
        if kind == INT_LIST:
            return [self.varint() for _ in range(self.count())], None
        if kind == OBJECT_TYPE:
            return (self.varint(), self.varint()), None
        if kind == OBJECT_ID:
            return (self.varint(), self.varint(), self.varint()), None
        if kind == FLOAT:
            import struct
            return struct.unpack(">f", self.take(4))[0], None
        raise ValueError(f"unknown TDF type {kind} at {self.at - 1}")

    def union_element(self) -> tuple[int, list[Field] | None]:
        member = self.byte()
        if member == UNION_UNSET:
            return member, None
        with self.nested():
            return member, self.fields()

    def field(self) -> Field:
        tag = decode_tag(self.take(3))
        kind = self.byte()
        value, extra = self.value(kind, tag)
        return Field(tag, kind, value, extra)

    def fields(self, top: bool = False) -> list[Field]:
        """A struct's fields up to its 0 end byte, or (top) every field to the end."""
        out = []
        while True:
            if self.at >= len(self.data):
                if top:
                    return out
                raise ValueError("TDF struct without its end")
            if not top and self.data[self.at] == 0:
                self.at += 1
                return out
            out.append(self.field())


def decode(data: bytes) -> list[Field]:
    return Reader(data).fields(top=True)


HEADER = 12


def decode_packet(data: bytes) -> tuple[Packet | None, bytes]:
    """One packet from the front of `data` and what is left; None if it is incomplete."""
    if len(data) < HEADER:
        return None, data
    be = lambda i: int.from_bytes(data[i:i + 2], "big")
    length = be(0)
    if len(data) < HEADER + length:
        return None, data
    packet = Packet(be(2), be(4), be(6), be(8), be(10), data[HEADER:HEADER + length])
    try:
        packet.fields = decode(packet.body)
    except ValueError as error:
        raise ValueError(f"{error} in component {packet.component:#x} command "
                         f"{packet.command:#x}; body {packet.body.hex()}") from error
    return packet, data[HEADER + length:]


def dump(fields: list[Field], indent: int = 0) -> str:
    pad = "  " * indent
    lines = []
    for f in fields:
        name = TYPE_NAMES.get(f.type, str(f.type))
        if f.type == STRUCT:
            lines.append(f"{pad}{f.tag} struct")
            lines.append(dump(f.value, indent + 1))
        elif f.type == UNION:
            if f.value is None:
                lines.append(f"{pad}{f.tag} union (unset)")
            else:
                lines.append(f"{pad}{f.tag} union member {f.extra}")
                lines.append(dump([f.value], indent + 1))
        elif f.type == LIST and f.extra == STRUCT:
            lines.append(f"{pad}{f.tag} list of {len(f.value)} structs")
            for i, item in enumerate(f.value):
                if isinstance(item, tuple):  # a union element
                    member, item = item
                    lines.append(f"{pad}  [{i}] union member {member}")
                    item = item or []
                else:
                    lines.append(f"{pad}  [{i}]")
                lines.append(dump(item, indent + 2))
        elif f.type == BLOB:
            lines.append(f"{pad}{f.tag} blob {f.value.hex()}")
        else:
            lines.append(f"{pad}{f.tag} {name} {f.value!r}")
    return "\n".join(line for line in lines if line)


# --- encoding --------------------------------------------------------------------------

def encode_varint(value: int) -> bytes:
    negative = value < 0
    value = -value if negative else value
    first = (value & 0x3F) | (0x40 if negative else 0)
    value >>= 6
    out = bytearray([first | (0x80 if value else 0)])
    while value:
        b = value & 0x7F
        value >>= 7
        out.append(b | (0x80 if value else 0))
    return bytes(out)


def _encode_value(kind: int, value: Any, extra: Any = None) -> bytes:
    if kind == INT:
        return encode_varint(int(value))
    if kind == STRING:
        raw = str(value).encode("utf-8") + b"\0"
        return encode_varint(len(raw)) + raw
    if kind == BLOB:
        return encode_varint(len(value)) + bytes(value)
    if kind == STRUCT:
        if isinstance(value, tuple):  # a union element of a list (see UNION_LISTS)
            member, fields = value
            return bytes([member]) + (b"" if fields is None else encode(fields) + b"\0")
        return encode(value) + b"\0"
    if kind == LIST:
        return bytes([extra]) + encode_varint(len(value)) + b"".join(
            _encode_value(extra, v) for v in value)
    if kind == MAP:
        key_type, value_type = extra
        return bytes([key_type, value_type]) + encode_varint(len(value)) + b"".join(
            _encode_value(key_type, k) + _encode_value(value_type, v) for k, v in value)
    if kind == UNION:
        if value is None:
            return bytes([UNION_UNSET])
        return bytes([extra]) + encode([value])
    if kind == INT_LIST:
        return encode_varint(len(value)) + b"".join(encode_varint(v) for v in value)
    if kind == OBJECT_TYPE:
        return b"".join(encode_varint(v) for v in value)
    if kind == OBJECT_ID:
        return b"".join(encode_varint(v) for v in value)
    raise ValueError(f"cannot encode TDF type {kind}")


def encode(fields: list[Field]) -> bytes:
    return b"".join(encode_tag(f.tag) + bytes([f.type]) + _encode_value(f.type, f.value, f.extra)
                    for f in fields)


def encode_packet(component: int, command: int, body: bytes, *, error: int = 0, type: int = 0,
                  id: int = 0) -> bytes:
    header = b"".join(v.to_bytes(2, "big") for v in (len(body), component, command, error, type, id))
    return header + body


# Short constructors for building replies.
def i(tag: str, value: int) -> Field: return Field(tag, INT, value)
def s(tag: str, value: str) -> Field: return Field(tag, STRING, value)
def blob(tag: str, value: bytes) -> Field: return Field(tag, BLOB, value)
def struct(tag: str, fields: list[Field]) -> Field: return Field(tag, STRUCT, fields)
def union(tag: str, member: int, inner: Field | None) -> Field: return Field(tag, UNION, inner, member)
def lst(tag: str, element: int, values: list) -> Field: return Field(tag, LIST, values, element)
def mp(tag: str, key_type: int, value_type: int, items: list) -> Field:
    return Field(tag, MAP, items, (key_type, value_type))
