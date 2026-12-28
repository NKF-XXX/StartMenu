#!/usr/bin/env python3
# Переводы строк TXT("…") для окна настроек (и любых других файлов).
#
#   python tools/i18n_settings.py missing [пути…] [-o файл.json]
#       Найти строки TXT("…"), которых нет в i18n/keys.json, и выдать шаблон для перевода:
#       {"русская строка": {"en": "", "de": "", …}, …}. По умолчанию пути: src/SettingsWindow.cpp src/settings
#   python tools/i18n_settings.py add файл.json
#       Дописать строки из заполненного шаблона в КОНЕЦ i18n/keys.json и во все 11 языковых файлов.
#       Существующие строки не меняются и не удаляются. Пустые переводы — ошибка (ничего не пишется).
#   python tools/i18n_settings.py check [пути…]
#       Проверить, что у каждой строки TXT("…") есть перевод во всех языках.
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
I18N = os.path.join(ROOT, "i18n")
LANGS = ["en", "de", "es", "fr", "it", "ja", "pl", "pt", "tr", "uk", "zh"]
DEFAULT_PATHS = ["src/SettingsWindow.cpp", "src/settings"]

TXT_RE = re.compile(r'TXT\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', re.S)
LIT_RE = re.compile(r'"((?:[^"\\]|\\.)*)"', re.S)


def unescape(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\", "'": "'"}.get(n, "\\" + n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strings_in(paths):
    found = []
    files = []
    for p in paths:
        p = os.path.join(ROOT, p)
        if os.path.isdir(p):
            for folder, _, names in sorted(os.walk(p)):  # и вложенные папки: src/widgets, src/settings
                files += [os.path.join(folder, n) for n in sorted(names) if n.endswith((".cpp", ".h"))]
        elif os.path.isfile(p):
            files.append(p)
    for f in files:
        text = open(f, encoding="utf-8").read()
        text = re.sub(r"(?m)^\s*//[^\n]*", "", text)  # закомментированные строки (примеры в заглушках) не считаем
        for m in TXT_RE.finditer(text):
            s = "".join(unescape(x) for x in LIT_RE.findall(m.group(1)))
            if s not in found:
                found.append(s)
    return found


def read(name):
    with open(os.path.join(I18N, name), "rb") as f:
        return f.read().decode("utf-8")


def append_entries(name, entries, closing):
    raw = read(name)
    nl = "\r\n" if "\r\n" in raw else "\n"
    body = raw.rstrip()
    assert body.endswith(closing), name
    body = body[: -len(closing)].rstrip()
    body += "," + nl + ("," + nl).join(entries) + nl + closing + nl
    with open(os.path.join(I18N, name), "wb") as f:
        f.write(body.encode("utf-8"))


def cmd_missing(args):
    out = None
    if "-o" in args:
        i = args.index("-o")
        out = args[i + 1]
        args = args[:i] + args[i + 2 :]
    keys = set(json.loads(read("keys.json")))
    missing = [s for s in strings_in(args or DEFAULT_PATHS) if s not in keys]
    tpl = {s: {l: "" for l in LANGS} for s in missing}
    text = json.dumps(tpl, ensure_ascii=False, indent=2)
    if out:
        open(out, "w", encoding="utf-8").write(text + "\n")
        print(f"{len(missing)} строк(и) без перевода → {out}")
    else:
        print(text)


def cmd_add(args):
    data = json.load(open(args[0], encoding="utf-8"))
    keys = json.loads(read("keys.json"))
    new = [s for s in data if s not in keys]
    bad = [(s, l) for s in new for l in LANGS if not str(data[s].get(l, "")).strip()]
    if bad:
        for s, l in bad[:20]:
            print(f"нет перевода [{l}]: {s}")
        sys.exit(1)
    if not new:
        print("Нечего добавлять — все строки уже есть.")
        return
    start = len(keys)
    append_entries("keys.json", [json.dumps(s, ensure_ascii=False) for s in new], "]")
    for l in LANGS:
        entries = [json.dumps(str(start + i)) + ": " + json.dumps(data[s][l], ensure_ascii=False) for i, s in enumerate(new)]
        append_entries(f"{l}.json", entries, "}")
    # Проверка: всё читается и индексы на месте
    keys2 = json.loads(read("keys.json"))
    assert len(keys2) == start + len(new)
    for l in LANGS:
        m = json.loads(read(f"{l}.json"))
        assert m[str(len(keys2) - 1)] == data[new[-1]][l], l
    print(f"Добавлено {len(new)} строк(и): индексы {start}…{start + len(new) - 1}")


def cmd_check(args):
    keys = json.loads(read("keys.json"))
    index = {s: str(i) for i, s in enumerate(keys)}
    maps = {l: json.loads(read(f"{l}.json")) for l in LANGS}
    problems = 0
    for s in strings_in(args or DEFAULT_PATHS):
        if s not in index:
            print(f"нет в keys.json: {s}")
            problems += 1
            continue
        for l in LANGS:
            if not maps[l].get(index[s], "").strip():
                print(f"нет перевода [{l}]: {s}")
                problems += 1
    print("OK" if not problems else f"Проблем: {problems}")
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    if len(sys.argv) < 2 or sys.argv[1] not in ("missing", "add", "check"):
        print(__doc__ or open(__file__, encoding="utf-8").read().split("import json")[0])
        sys.exit(2)
    {"missing": cmd_missing, "add": cmd_add, "check": cmd_check}[sys.argv[1]](sys.argv[2:])
