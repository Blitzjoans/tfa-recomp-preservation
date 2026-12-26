"""work/generated/register_functions.cpp's one 150,000-line constructor as a table and a loop.

    python android/function_table.py <register_functions.cpp> <out.cpp>

Clang needs many minutes for that single function, even unoptimized; the table takes it seconds.
"""
import re
import sys

ENTRY = re.compile(r"\s*g_ps2RecompiledFunctionTable\[(\d+)\] = (\w+); //.*")

with open(sys.argv[1], encoding="utf-8") as f:
    lines = f.read().splitlines()
start = lines.index("namespace {")
entries, rest = [], []
for line in lines[start:]:
    m = ENTRY.fullmatch(line)
    (entries if m else rest).append(m.groups() if m else line.strip())
expected = ["namespace {", "struct GeneratedFunctionTableInitializer {", "GeneratedFunctionTableInitializer() {", "}", "};",
            "static const GeneratedFunctionTableInitializer g_generatedFunctionTableInitializer;", "}"]
if [r for r in rest if r] != expected or not entries:
    sys.exit(f"{sys.argv[1]}: not the constructor this script knows")

out = lines[:start] + ["namespace {", "struct Entry { uint32_t slot; PS2Runtime::RecompiledFunction function; };", "const Entry kEntries[] = {"]
out += [f"{{{slot}u, {name}}}," for slot, name in entries]
out += ["};", "struct GeneratedFunctionTableInitializer {", "    GeneratedFunctionTableInitializer() {",
        "        for (const Entry &e : kEntries)", "            g_ps2RecompiledFunctionTable[e.slot] = e.function;", "    }", "};",
        "const GeneratedFunctionTableInitializer g_generatedFunctionTableInitializer;", "}", ""]
with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out))
print(f"{len(entries)} functions in the table")
