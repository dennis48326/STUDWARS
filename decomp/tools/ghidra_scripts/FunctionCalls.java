// Every function: entry, body size, and its direct call targets in address order.
// args: <out.tsv>   lines: entry \t size \t target,target,...
// @category Xbox
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;

public class FunctionCalls extends GhidraScript {
    @Override
    public void run() throws Exception {
        PrintWriter out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        Listing l = currentProgram.getListing();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            StringBuilder sb = new StringBuilder();
            InstructionIterator it = l.getInstructions(f.getBody(), true);
            while (it.hasNext()) {
                Instruction in = it.next();
                if (!in.getFlowType().isCall()) continue;
                for (Reference r : in.getReferencesFrom()) {
                    if (!r.getReferenceType().isCall()) continue;
                    if (sb.length() > 0) sb.append(',');
                    sb.append(r.getToAddress().toString());
                }
            }
            out.println(f.getEntryPoint() + "\t" + f.getBody().getNumAddresses() + "\t" + sb);
        }
        out.close();
    }
}
