// Post-analysis report: function counts, disassembly errors, paired-single use, and a
// decompile smoke test. Writes <project dir>/../analysis/ghidra_report.txt via args[0].
// @category GameCube
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import java.io.*;

public class Stage2Report extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        PrintWriter out = new PrintWriter(new FileWriter(args.length > 0 ? args[0] : "ghidra_report.txt"));
        Listing listing = currentProgram.getListing();
        int funcs = currentProgram.getFunctionManager().getFunctionCount();
        int errors = currentProgram.getBookmarkManager().getBookmarkCount("Error");
        long ps = 0, insns = 0;
        InstructionIterator ii = listing.getInstructions(true);
        Function firstPs = null;
        while (ii.hasNext()) {
            Instruction i = ii.next();
            insns++;
            String m = i.getMnemonicString();
            if (m.startsWith("ps_") || m.startsWith("psq_")) {
                ps++;
                if (firstPs == null) firstPs = listing.getFunctionContaining(i.getAddress());
            }
        }
        out.println("functions: " + funcs);
        out.println("instructions: " + insns);
        out.println("paired-single instructions: " + ps);
        out.println("error bookmarks: " + errors);
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        int ok = 0, fail = 0, n = 0;
        FunctionIterator fi = listing.getFunctions(true);
        while (fi.hasNext() && n < 400) {
            Function f = fi.next();
            if (n++ % 1 != 0) continue;
            DecompileResults r = d.decompileFunction(f, 30, monitor);
            if (r != null && r.decompileCompleted()) ok++; else fail++;
        }
        out.println("decompile sample (first 400 functions): " + ok + " ok, " + fail + " failed");
        if (firstPs != null) {
            DecompileResults r = d.decompileFunction(firstPs, 60, monitor);
            out.println("\n--- paired-single example: " + firstPs.getName() + " @ " + firstPs.getEntryPoint());
            out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : r.getErrorMessage());
        }
        Function f = getFunctionAt(toAddr(0x8008B70CL));
        if (f != null) {
            DecompileResults r = d.decompileFunction(f, 60, monitor);
            out.println("\n--- " + f.getName() + " @ " + f.getEntryPoint());
            out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : r.getErrorMessage());
        }
        d.dispose();
        out.close();
        println("report written");
    }
}
