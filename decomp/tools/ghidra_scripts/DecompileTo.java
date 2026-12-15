// Decompile functions to a text file. args: <out file> <hex address>...
// @category GameCube
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.io.*;

public class DecompileTo extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        PrintWriter out = new PrintWriter(new FileWriter(args[0]));
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        for (int i = 1; i < args.length; i++) {
            Function f = getFunctionAt(toAddr(Long.parseLong(args[i], 16)));
            if (f == null) { out.println("// no function at " + args[i]); continue; }
            DecompileResults r = d.decompileFunction(f, 60, monitor);
            out.println("// " + f.getName(true) + " @ " + f.getEntryPoint());
            out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : r.getErrorMessage());
        }
        d.dispose();
        out.close();
    }
}
