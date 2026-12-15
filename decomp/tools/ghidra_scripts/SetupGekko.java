// Pre-analysis setup for the LEGO Star Wars main.elf:
// sets the small-data base registers (r2, r13) over all code so the decompiler resolves
// r2/r13-relative globals, and creates functions at every symbol from stage 1.
// @category GameCube
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.*;
import java.math.BigInteger;

public class SetupGekko extends GhidraScript {
    @Override
    public void run() throws Exception {
        long r13 = 0x8040FA40L, r2 = 0x8041FA40L;
        ProgramContext ctx = currentProgram.getProgramContext();
        Register R13 = currentProgram.getRegister("r13");
        Register R2 = currentProgram.getRegister("r2");
        for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
            if (!b.isExecute()) continue;
            ctx.setValue(R13, b.getStart(), b.getEnd(), BigInteger.valueOf(r13));
            ctx.setValue(R2, b.getStart(), b.getEnd(), BigInteger.valueOf(r2));
            println("r2/r13 set on " + b.getName());
        }
        int made = 0;
        SymbolIterator it = currentProgram.getSymbolTable().getAllSymbols(true);
        Listing listing = currentProgram.getListing();
        java.util.List<Address> starts = new java.util.ArrayList<>();
        while (it.hasNext()) {
            Symbol s = it.next();
            MemoryBlock b = currentProgram.getMemory().getBlock(s.getAddress());
            if (b != null && b.isExecute()) starts.add(s.getAddress());
        }
        for (Address a : starts) {
            if (listing.getFunctionAt(a) != null) continue;
            disassemble(a);
            if (createFunction(a, null) != null) made++;
        }
        println("functions created from symbols: " + made + " of " + starts.size());
    }
}
