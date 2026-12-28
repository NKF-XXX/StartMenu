# Ninja иногда теряет список заголовков файла: .h поправили, а .cpp не пересобрался, и программа падает в случайном месте.
# Находим такие .cpp сами и обновляем им время — сборка их возьмёт. Запуск: python tools/stale.py (зовёт build.cmd)
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
OBJ = os.path.join(ROOT, "build", "CMakeFiles", "StartMenu.dir", "src")
direct = {}


def includes(path):
    if path not in direct:
        out = set()
        with open(path, encoding="utf-8", errors="ignore") as f:
            for name in re.findall(r'^\s*#include\s+"([^"]+)"', f.read(), re.M):
                for base in (os.path.dirname(path), SRC):
                    full = os.path.normpath(os.path.join(base, name))
                    if os.path.exists(full):
                        out.add(full)
                        break
        direct[path] = out
    return direct[path]


def headers(path):
    seen, queue = set(), [path]
    while queue:
        for h in includes(queue.pop()):
            if h not in seen:
                seen.add(h)
                queue.append(h)
    return seen


count = 0
for folder, _, names in os.walk(SRC):
    for name in names:
        if name.endswith(".cpp"):
            src = os.path.normpath(os.path.join(folder, name))
            obj = os.path.join(OBJ, os.path.relpath(src, SRC) + ".obj")
            if os.path.exists(obj) and any(os.path.getmtime(h) > os.path.getmtime(obj) for h in headers(src)):
                os.utime(src)
                count += 1
print("stale:", count)
