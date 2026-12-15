// Apply recovered names to the program.
// args: <ghidra_symbols.txt> <classes.tsv>
//  - "Class::Method 0xADDR f" lines rename/create functions inside a Class namespace
//    (Unreal classes become Ghidra classes, so `this` gets typed per class)
//  - classes.tsv vtables are labelled Class::__vt
// @category GameCube
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class ApplyNames extends GhidraScript {
    Map<String, Namespace> spaces = new HashMap<>();

    Namespace ns(String path) throws Exception {
        if (path.isEmpty()) return currentProgram.getGlobalNamespace();
        Namespace n = spaces.get(path);
        if (n != null) return n;
        SymbolTable st = currentProgram.getSymbolTable();
        int i = path.lastIndexOf("::");
        Namespace parent = i < 0 ? currentProgram.getGlobalNamespace() : ns(path.substring(0, i));
        String leaf = i < 0 ? path : path.substring(i + 2);
        n = st.getNamespace(leaf, parent);
        if (n == null) {
            boolean isClass = leaf.matches("[AUF][A-Z].*");
            n = isClass ? st.createClass(parent, leaf, SourceType.IMPORTED)
                        : st.createNameSpace(parent, leaf, SourceType.IMPORTED);
        }
        spaces.put(path, n);
        return n;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        int renamed = 0, created = 0;
        FunctionManager fm = currentProgram.getFunctionManager();
        for (String line : java.nio.file.Files.readAllLines(new File(args[0]).toPath())) {
            String[] p = line.trim().split("\\s+");
            if (p.length < 2 || p[0].startsWith("fn_")) continue;
            Address a = toAddr(Long.decode(p[1]));
            Function f = fm.getFunctionAt(a);
            if (f == null) {
                disassemble(a);
                f = createFunction(a, null);
                if (f == null) continue;
                created++;
            }
            String full = p[0];
            int i = full.lastIndexOf("::");
            Namespace n = i < 0 ? currentProgram.getGlobalNamespace() : ns(full.substring(0, i));
            String leaf = i < 0 ? full : full.substring(i + 2);
            f.setName(leaf, SourceType.IMPORTED);
            f.setParentNamespace(n);
            renamed++;
        }
        int vts = 0;
        List<String> rows = java.nio.file.Files.readAllLines(new File(args[1]).toPath());
        for (String line : rows.subList(1, rows.size())) {
            String[] p = line.split("\t", -1);
            if (p.length < 9 || p[8].isEmpty()) continue;
            Address a = toAddr(Long.parseLong(p[8], 16));
            createLabel(a, "__vt", ns(p[0]), true, SourceType.IMPORTED);
            vts++;
        }
        println("functions renamed: " + renamed + " (created " + created + "), vtables labelled: " + vts);
    }
}
