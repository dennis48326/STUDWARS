// For every defined string (ASCII or UTF-16): the functions that reference it.
// args: <out.tsv>   lines: function entry \t function name \t string address \t string
// @category Xbox
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.address.*;
import java.io.*;

public class StringXrefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        PrintWriter out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        Listing l = currentProgram.getListing();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        int n = 0;
        for (Data d : l.getDefinedData(true)) {
            if (!d.hasStringValue()) continue;
            Object v = d.getValue();
            if (v == null) continue;
            String s = v.toString().replace('\t', ' ').replace('\n', ' ').replace('\r', ' ');
            for (Reference r : rm.getReferencesTo(d.getAddress())) {
                Function f = fm.getFunctionContaining(r.getFromAddress());
                if (f == null) continue;
                out.println(f.getEntryPoint() + "\t" + f.getName() + "\t" + d.getAddress() + "\t" + s);
                n++;
            }
        }
        out.close();
        println("string xrefs: " + n + ", functions: " + fm.getFunctionCount());
    }
}
