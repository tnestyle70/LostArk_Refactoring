"""Generate the one shared field order for the runtime effect reader and writer."""
import argparse
import hashlib
import json
import re
from pathlib import Path

CLIENT = Path(__file__).resolve().parents[2] / "Client"
PUBLIC = CLIENT / "Public"
OUTPUT = CLIENT / "Private" / "Effect_RuntimeBinary_Fields.inl"
SCALARS = {
    "bool", "bool_t", "uint8_t", "int32_t", "uint32_t", "uint64_t",
    "f32_t", "f64_t", "float", "float2_t", "float3_t", "float4_t", "string",
}
CONTAINERS = {"array", "vector", "optional", "map"}


def skip_braces(body, start):
    level = 1
    for pos in range(start + 1, len(body)):
        if body[pos] == "{":
            level += 1
        if body[pos] == "}":
            level -= 1
            if not level:
                return pos + 1
    raise ValueError("unterminated brace")


def read_fields(name, body):
    # Admission is deliberately narrow. New declarators must add an explicit rule.
    fields = []
    while body.strip():
        body = body.lstrip()
        method = re.match(r"bool(?:_t)?\s+(?:operator==|Is_\w+)\s*\([^)]*\)\s*const\s*", body)
        if method:
            if body[method.end()] == "{":
                body = body[skip_braces(body, method.end()):]
            else:
                assert body[method.end():].startswith("= default;")
                body = body[method.end() + len("= default;"):]
            continue
        decl, sep, body = body.partition(";")
        if not sep:
            raise ValueError(f"{name}: missing semicolon {decl}")
        decl = " ".join(decl.split()).replace("Engine::", "").replace("std::", "")
        while "{" in decl:
            start = decl.index("{")
            decl = decl[:start] + decl[skip_braces(decl, start):]
        match = re.fullmatch(r"(\w+(?:<.*>)?)\s+(.+)", decl.strip())
        if not match:
            raise ValueError(f"{name}: unsupported declaration {decl}")
        field_type = match[1].replace(" ", "")
        for var in match[2].split(","):
            field = var.partition("=")[0].strip()
            if not re.fullmatch(r"\w+", field):
                raise ValueError(f"{name}: unsupported field {field}")
            fields.append((field_type, field))
    if not fields:
        raise ValueError(f"{name}: no fields")
    return fields


def collect():
    records = {}
    enums = {}
    paths = [PUBLIC / "EffectDataFormat.h", PUBLIC / "WorldObjectDataFormat.h"]
    seen = set()
    while paths:
        path = paths.pop()
        if path in seen:
            continue
        seen.add(path)
        text = re.sub(r"//[^\n]*|/\*.*?\*/", "", path.read_text(encoding="utf-8-sig"), flags=re.S)
        for include in re.findall(r'^#include "(Effect\w+\.h)"', text, flags=re.M):
            paths.append(PUBLIC / include)
        for name, body in re.findall(r"^struct\s+(\w+)\s*(?:final\s*)?\{(.*?)^\};", text, re.S | re.M):
            records[name] = body
        for name, body in re.findall(r"^enum class\s+(\w+)\s*:\s*(?:uint8_t|uint32_t)\s*\{(.*?)^\};", text, re.S | re.M):
            enums[name] = [part.strip() for part in body.split(",") if part.strip()]
    schema = {}
    pending = ["EFFECT_DOCUMENT_DESC"]
    while pending:
        name = pending.pop()
        if name in schema or name in SCALARS or name in CONTAINERS:
            continue
        if name in enums:
            if not 1 <= len(enums[name]) <= 256 or not all(re.fullmatch(r"\w+", token) for token in enums[name]):
                raise ValueError(f"{name} needs an explicit enum encoding")
            schema[name] = {"enum": enums[name]}
            continue
        if name not in records:
            raise ValueError(f"unsupported field type {name}")
        fields = read_fields(name, records[name])
        schema[name] = {"fields": fields}
        for field_type, _ in fields:
            pending.extend(re.findall(r"\b[A-Za-z_]\w*", field_type))
    return schema


def generate():
    schema = collect()
    digest = hashlib.sha256(json.dumps(schema, sort_keys=True, separators=(",", ":")).encode()).digest()
    out = [
        f"// schema-sha256: {digest.hex()}",
        "// Tools/RuntimeData/generate_effect_fields.py로 생성한다. 읽기와 쓰기가 같은 필드 순서를 사용한다.",
        "inline constexpr std::array<unsigned char, 32> SCHEMA_HASH",
        "{",
    ]
    for i in range(0, 32, 8):
        out.append("\t" + ", ".join(f"0x{x:02x}" for x in digest[i:i+8]) + ",")
    out.append("};")
    # Decoding rejects impossible array lengths before reserving storage.
    def minimum_size(name):
        if name.startswith("optional<"):
            return 1
        if name.startswith(("vector<", "map<")) or name == "string":
            return 4
        if name.startswith("array<"):
            field_type, count = name[6:-1].rsplit(",", 1)
            return minimum_size(field_type) * int(count.rstrip("u"))
        if name in SCALARS:
            return {"bool_t": 1, "bool": 1, "uint8_t": 1, "uint64_t": 8, "f64_t": 8,
                    "float2_t": 8, "float3_t": 12, "float4_t": 16}.get(name, 4)
        if "enum" in schema[name]:
            return 1
        return sum(minimum_size(field_type) for field_type, _ in schema[name]["fields"])

    vector_types = {field_type[7:-1] for decl in schema.values()
                    for field_type, _ in decl.get("fields", ()) if field_type.startswith("vector<")}
    out += ["", "template<class T> inline constexpr size_t MIN_RECORD_BYTES = 0;"]
    for name in sorted(vector_types):
        out.append(f"template<> inline constexpr size_t MIN_RECORD_BYTES<{name}> = {minimum_size(name)}u;")
    count = 0
    for name, desc in sorted(schema.items()):
        if "enum" in desc:
            out += ["", f"static constexpr uint8_t Last_Enum(std::type_identity<{name}>)",
                    "{", f"\treturn static_cast<uint8_t>({name}::{desc['enum'][-1]});", "}"]
            continue
        fields = desc["fields"]
        count += len(fields)
        out += ["", "template<class Archive, class Record>",
                f"static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<{name}>)", "{"]
        for i, (_, field) in enumerate(fields):
            prefix = "\treturn " if not i else "\t\t"
            suffix = ";" if i + 1 == len(fields) else " &&"
            out.append(f"{prefix}io.Field(value.{field}){suffix}")
        out += ["}"]
    print(f"{len(schema)} types, {count} fields, schema {digest.hex()}")
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    expected = generate()
    if args.check:
        if OUTPUT.read_text(encoding="utf-8") != expected:
            raise SystemExit("effect binary schema is out of date")
    else:
        OUTPUT.write_text(expected, encoding="utf-8", newline="\n")
