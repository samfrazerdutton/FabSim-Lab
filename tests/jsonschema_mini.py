#!/usr/bin/env python3
"""A minimal JSON Schema validator covering the subset FabSim-Lab uses.

Why this exists: the schemas under ``shared/schemas/v1/`` are the single source
of truth for every inter-project message, so validating real emitted events
against them has to be part of the test suite rather than an optional extra.
That means it must run on a bare Python 3.12 with no ``pip install`` — see
``docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md`` for the same
reasoning applied to C++.

If the real ``jsonschema`` package is installed, ``validate()`` in
``test_schema_conformance.py`` prefers it and this module is only the fallback.
When both run, they must agree; a disagreement is a bug in this module.

Supported keywords, which is exactly what the FabSim-Lab schemas use:

    type, enum, const, required, properties, additionalProperties (bool or
    schema), patternProperties, minProperties, maxProperties, items,
    minItems, maxItems, minimum, maximum, exclusiveMinimum, exclusiveMaximum,
    multipleOf, minLength, maxLength, pattern, $ref (same-document only),
    $defs, allOf, anyOf, oneOf, not

Anything else in a schema is reported as unsupported rather than silently
ignored, because a silently ignored constraint is a schema that is not actually
being enforced.
"""

from __future__ import annotations

import re
from typing import Any

# Keywords that carry no validation semantics for our purposes.
_ANNOTATIONS = frozenset(
    {
        "$schema",
        "$id",
        "$comment",
        "title",
        "description",
        "default",
        "examples",
        "deprecated",
        "readOnly",
        "writeOnly",
        "$defs",
    }
)

_SUPPORTED = frozenset(
    {
        "type",
        "enum",
        "const",
        "required",
        "properties",
        "additionalProperties",
        "patternProperties",
        "minProperties",
        "maxProperties",
        "items",
        "prefixItems",
        "minItems",
        "maxItems",
        "uniqueItems",
        "minimum",
        "maximum",
        "exclusiveMinimum",
        "exclusiveMaximum",
        "multipleOf",
        "minLength",
        "maxLength",
        "pattern",
        "$ref",
        "allOf",
        "anyOf",
        "oneOf",
        "not",
    }
)


class SchemaError(Exception):
    """The schema itself is malformed or uses an unsupported keyword."""


class ValidationError(Exception):
    """An instance does not satisfy the schema. ``path`` locates the failure."""

    def __init__(self, message: str, path: str) -> None:
        super().__init__(f"{path or '<root>'}: {message}")
        self.message = message
        self.path = path


def _type_name(value: Any) -> str:
    if value is None:
        return "null"
    if isinstance(value, bool):
        return "boolean"
    if isinstance(value, int):
        return "integer"
    if isinstance(value, float):
        return "number"
    if isinstance(value, str):
        return "string"
    if isinstance(value, list):
        return "array"
    if isinstance(value, dict):
        return "object"
    return type(value).__name__


def _matches_type(value: Any, expected: str) -> bool:
    actual = _type_name(value)
    if expected == "number":
        # JSON Schema: an integer is a number. A bool is not, despite Python.
        return actual in ("number", "integer")
    if expected == "integer":
        # 5.0 is a valid integer in JSON Schema if it has zero fractional part.
        if actual == "integer":
            return True
        return actual == "number" and float(value).is_integer()
    return actual == expected


def _resolve_ref(ref: str, root: dict[str, Any]) -> dict[str, Any]:
    if not ref.startswith("#"):
        raise SchemaError(f"only same-document $ref is supported, got {ref!r}")
    node: Any = root
    for token in ref.lstrip("#").strip("/").split("/"):
        if not token:
            continue
        token = token.replace("~1", "/").replace("~0", "~")
        if not isinstance(node, dict) or token not in node:
            raise SchemaError(f"$ref {ref!r} does not resolve")
        node = node[token]
    if not isinstance(node, dict):
        raise SchemaError(f"$ref {ref!r} does not point at a schema object")
    return node


def _check_unsupported(schema: dict[str, Any]) -> None:
    unknown = set(schema) - _SUPPORTED - _ANNOTATIONS
    if unknown:
        raise SchemaError("unsupported schema keyword(s): " + ", ".join(sorted(unknown)))


def validate(
    instance: Any, schema: dict[str, Any], root: dict[str, Any] | None = None, path: str = ""
) -> None:
    """Raise ValidationError if ``instance`` does not satisfy ``schema``."""
    if root is None:
        root = schema
    if schema is True:
        return
    if schema is False:
        raise ValidationError("schema is false: nothing validates", path)
    if not isinstance(schema, dict):
        raise SchemaError(f"schema at {path or '<root>'} is not an object")

    _check_unsupported(schema)

    if "$ref" in schema:
        validate(instance, _resolve_ref(schema["$ref"], root), root, path)
        # Draft 2020-12 allows siblings alongside $ref; keep checking them.

    # --- type -----------------------------------------------------------
    if "type" in schema:
        expected = schema["type"]
        options = expected if isinstance(expected, list) else [expected]
        if not any(_matches_type(instance, opt) for opt in options):
            raise ValidationError(
                f"expected type {'/'.join(options)}, got {_type_name(instance)}", path
            )

    # --- enum / const ---------------------------------------------------
    if "enum" in schema and instance not in schema["enum"]:
        raise ValidationError(f"{instance!r} is not one of {schema['enum']!r}", path)
    if "const" in schema and instance != schema["const"]:
        raise ValidationError(f"{instance!r} is not {schema['const']!r}", path)

    # --- composition ----------------------------------------------------
    for sub in schema.get("allOf", []):
        validate(instance, sub, root, path)
    if "anyOf" in schema:
        errors = []
        for sub in schema["anyOf"]:
            try:
                validate(instance, sub, root, path)
                break
            except ValidationError as exc:
                errors.append(str(exc))
        else:
            raise ValidationError("matched none of anyOf: " + "; ".join(errors), path)
    if "oneOf" in schema:
        passed = 0
        for sub in schema["oneOf"]:
            try:
                validate(instance, sub, root, path)
                passed += 1
            except ValidationError:
                pass
        if passed != 1:
            raise ValidationError(f"matched {passed} oneOf branches, expected 1", path)
    if "not" in schema:
        try:
            validate(instance, schema["not"], root, path)
        except ValidationError:
            pass
        else:
            raise ValidationError("matched a 'not' schema", path)

    # --- numbers --------------------------------------------------------
    if isinstance(instance, int | float) and not isinstance(instance, bool):
        if "minimum" in schema and instance < schema["minimum"]:
            raise ValidationError(f"{instance} < minimum {schema['minimum']}", path)
        if "maximum" in schema and instance > schema["maximum"]:
            raise ValidationError(f"{instance} > maximum {schema['maximum']}", path)
        if "exclusiveMinimum" in schema and instance <= schema["exclusiveMinimum"]:
            raise ValidationError(
                f"{instance} <= exclusiveMinimum {schema['exclusiveMinimum']}", path
            )
        if "exclusiveMaximum" in schema and instance >= schema["exclusiveMaximum"]:
            raise ValidationError(
                f"{instance} >= exclusiveMaximum {schema['exclusiveMaximum']}", path
            )
        if "multipleOf" in schema:
            quotient = instance / schema["multipleOf"]
            if abs(quotient - round(quotient)) > 1e-9:
                raise ValidationError(
                    f"{instance} is not a multiple of {schema['multipleOf']}", path
                )

    # --- strings --------------------------------------------------------
    if isinstance(instance, str):
        if "minLength" in schema and len(instance) < schema["minLength"]:
            raise ValidationError(f"length {len(instance)} < minLength {schema['minLength']}", path)
        if "maxLength" in schema and len(instance) > schema["maxLength"]:
            raise ValidationError(f"length {len(instance)} > maxLength {schema['maxLength']}", path)
        if "pattern" in schema and re.search(schema["pattern"], instance) is None:
            raise ValidationError(
                f"{instance!r} does not match pattern {schema['pattern']!r}", path
            )

    # --- arrays ---------------------------------------------------------
    if isinstance(instance, list):
        if "minItems" in schema and len(instance) < schema["minItems"]:
            raise ValidationError(f"{len(instance)} items < minItems {schema['minItems']}", path)
        if "maxItems" in schema and len(instance) > schema["maxItems"]:
            raise ValidationError(f"{len(instance)} items > maxItems {schema['maxItems']}", path)
        if schema.get("uniqueItems") and len({repr(item) for item in instance}) != len(instance):
            raise ValidationError("items are not unique", path)
        prefix = schema.get("prefixItems", [])
        for index, item in enumerate(instance):
            if index < len(prefix):
                validate(item, prefix[index], root, f"{path}[{index}]")
            elif "items" in schema:
                validate(item, schema["items"], root, f"{path}[{index}]")

    # --- objects --------------------------------------------------------
    if isinstance(instance, dict):
        for key in schema.get("required", []):
            if key not in instance:
                raise ValidationError(f"missing required property {key!r}", path)
        if "minProperties" in schema and len(instance) < schema["minProperties"]:
            raise ValidationError(
                f"{len(instance)} properties < minProperties {schema['minProperties']}",
                path,
            )
        if "maxProperties" in schema and len(instance) > schema["maxProperties"]:
            raise ValidationError(
                f"{len(instance)} properties > maxProperties {schema['maxProperties']}",
                path,
            )

        properties = schema.get("properties", {})
        pattern_properties = schema.get("patternProperties", {})
        additional = schema.get("additionalProperties", True)

        for key, value in instance.items():
            child = f"{path}.{key}" if path else key
            handled = False
            if key in properties:
                validate(value, properties[key], root, child)
                handled = True
            for pattern, sub in pattern_properties.items():
                if re.search(pattern, key):
                    validate(value, sub, root, child)
                    handled = True
            if handled:
                continue
            if additional is False:
                raise ValidationError(f"additional property {key!r} is not allowed", path)
            if isinstance(additional, dict):
                validate(value, additional, root, child)


def validate_schema_is_supported(schema: dict[str, Any]) -> None:
    """Walk a schema and raise SchemaError on any keyword we do not enforce.

    Called by the conformance test on every shipped schema, so a constraint
    added to a schema that this validator cannot check fails loudly instead of
    being quietly unenforced.
    """

    def walk(node: Any) -> None:
        if isinstance(node, dict):
            _check_unsupported(node)
            for key, value in node.items():
                if key in ("properties", "patternProperties", "$defs"):
                    if isinstance(value, dict):
                        for sub in value.values():
                            walk(sub)
                elif key in ("items", "additionalProperties", "not"):
                    walk(value)
                elif key in ("allOf", "anyOf", "oneOf", "prefixItems") and isinstance(value, list):
                    for sub in value:
                        walk(sub)
        elif isinstance(node, list):
            for sub in node:
                walk(sub)

    walk(schema)
