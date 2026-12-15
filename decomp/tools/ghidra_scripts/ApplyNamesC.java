// Apply recovered names and source files (plain C program, no namespaces).
// args: <ghidra_symbols.txt> <files.tsv>
//  - "name 0xADDR f" lines rename/create functions (fn_ names only create)
//  - files.tsv: each function gets a plate comment "source: <file> (<how>)"
// @category GameCube
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;
import java.io.File;
import java.nio.file.Files;

public class ApplyNamesC extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        FunctionManager fm = currentProgram.getFunctionManager();
        int renamed = 0, created = 0, commented = 0;
        for (String line : Files.readAllLines(new File(args[0]).toPath())) {
            String[] p = line.trim().split("\\s+");
            if (p.length < 2) continue;
            Address a = toAddr(Long.decode(p[1]));
            Function f = fm.getFunctionAt(a);
            if (f == null) {
                disassemble(a);
                f = createFunction(a, null);
                if (f == null) continue;
                created++;
            }
            if (p[0].startsWith("fn_")) continue;
            f.setName(p[0], SourceType.IMPORTED);
            renamed++;
        }
        boolean first = true;
        for (String line : Files.readAllLines(new File(args[1]).toPath())) {
            if (first) { first = false; continue; }
            String[] p = line.split("\t");
            Function f = fm.getFunctionAt(toAddr(Long.parseLong(p[0], 16)));
            if (f == null) continue;
            f.setComment("source: " + p[2] + " (" + p[3] + ")");
            commented++;
        }
        println("names applied " + renamed + ", functions created " + created + ", source comments " + commented);
    }
}
