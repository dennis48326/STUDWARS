// Decompile every function into one text file (for grep). args: <out.c>
// @category GameCube
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.io.*;

public class DecompileAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        PrintWriter out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        int ok = 0, bad = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            DecompileResults r = d.decompileFunction(f, 60, monitor);
            out.println("// ==== " + f.getName() + " @ " + f.getEntryPoint());
            if (r.decompileCompleted()) { out.println(r.getDecompiledFunction().getC()); ok++; }
            else { out.println("// FAILED: " + r.getErrorMessage()); bad++; }
        }
        out.close();
        println("decompiled " + ok + ", failed " + bad);
    }
}
