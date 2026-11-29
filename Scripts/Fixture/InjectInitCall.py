#!/usr/bin/env python3
"""Inserts the TXMS init call from the package template into decoded Smali methods.

Each target is 'Lpackage/Class;->method(signature)V'. The call goes right after the first
invoke-super of that method, with p0 (the Context instance) as argument.
"""
import argparse
import re
import sys
from pathlib import Path

initMarker = "LTXMS/Bridge/NativeBridge;->Initialize(Landroid/content/Context;)V"


def ReadTemplate(path):
    lines = [line for line in Path(path).read_text().splitlines() if line.strip() and not line.startswith("#")]
    if len(lines) != 1 or initMarker not in lines[0] or "{CONTEXT}" not in lines[0]:
        raise ValueError("unexpected InitCall.smali template")
    return lines[0]


def Inject(smaliRoot, target, template):
    match = re.fullmatch(r"L([\w/$]+);->(\w+)(\(.*\)V)", target)
    if not match:
        raise ValueError(f"bad target {target!r}")
    className, methodName, signature = match.groups()
    path = Path(smaliRoot) / f"{className}.smali"
    lines = path.read_text().splitlines()

    header = next((index for index, line in enumerate(lines)
                   if line.startswith(".method ") and line.endswith(f" {methodName}{signature}")), None)
    if header is None:
        raise ValueError(f"method not found: {target}")
    end = next(index for index in range(header, len(lines)) if lines[index].strip() == ".end method")
    body = lines[header:end]
    if any(initMarker in line for line in body):
        raise ValueError(f"init call already present: {target}")
    if " static " in f" {lines[header]} ":
        raise ValueError(f"static method has no Context in p0: {target}")
    superCall = next((header + offset for offset, line in enumerate(body)
                      if line.strip().startswith("invoke-super")), None)
    if superCall is None:
        raise ValueError(f"no invoke-super in {target}")

    lines.insert(superCall + 1, "")
    lines.insert(superCall + 2, template.replace("{CONTEXT}", "p0"))
    path.write_text("\n".join(lines) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--smali-root", required=True)
    parser.add_argument("--template", required=True)
    parser.add_argument("--target", action="append", required=True)
    arguments = parser.parse_args()
    try:
        template = ReadTemplate(arguments.template)
        for target in arguments.target:
            Inject(arguments.smali_root, target, template)
            print(f"init call injected: {target}")
    except (OSError, ValueError) as error:
        print(f"INJECT FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
