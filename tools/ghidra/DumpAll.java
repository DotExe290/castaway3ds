// Decompile every function of the open program to text, for offline searching (Castaway3DS).
// Output (folder given as the script argument, default C:/dev/castaway3ds/decomp):
//   funcs/<ADDR>_<name>.c   one decompiled function per file, header lists callers and callees
//   index.tsv               addr, name, size, n_callers, n_callees, file
//   calls.tsv               caller_addr, callee_addr
//   strings.tsv             string_addr, referencing function addrs, text
//   data_refs.tsv           function addr, every data address it reads/writes (for globals like 0x802d6a48)
// Run headless (see tools/ghidra/run_dump.bat). Read-only: the project is not modified.
//@category Castaway3DS

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class DumpAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args.length > 0 ? args[0] : "C:/dev/castaway3ds/decomp");
        File funcsDir = new File(out, "funcs");
        funcsDir.mkdirs();

        DecompInterface dec = new DecompInterface();
        DecompileOptions opt = new DecompileOptions();
        dec.setOptions(opt);
        dec.toggleCCode(true);
        dec.toggleSyntaxTree(false);
        dec.setSimplificationStyle("decompile");
        if (!dec.openProgram(currentProgram)) throw new Exception("decompiler failed to open program");

        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        Listing listing = currentProgram.getListing();
        int total = fm.getFunctionCount(), done = 0;

        try (PrintWriter index = w(new File(out, "index.tsv"));
             PrintWriter calls = w(new File(out, "calls.tsv"));
             PrintWriter drefs = w(new File(out, "data_refs.tsv"))) {
            index.println("addr\tname\tsize\tcallers\tcallees\tfile");
            for (Function f : fm.getFunctions(true)) {
                if (monitor.isCancelled()) break;
                String addr = f.getEntryPoint().toString();
                String file = addr + "_" + f.getName().replaceAll("[^A-Za-z0-9_]", "_") + ".c";
                Set<Function> callers = f.getCallingFunctions(monitor), callees = f.getCalledFunctions(monitor);
                for (Function c : callees) calls.println(addr + "\t" + c.getEntryPoint());

                // data addresses this function touches (globals / tables)
                TreeSet<String> data = new TreeSet<>();
                for (Address a : f.getBody().getAddresses(true)) {
                    for (Reference r : rm.getReferencesFrom(a)) {
                        if (r.getReferenceType().isData() && !r.isStackReference()) data.add(r.getToAddress().toString());
                    }
                }
                if (!data.isEmpty()) drefs.println(addr + "\t" + String.join(",", data));

                StringBuilder sb = new StringBuilder();
                sb.append("// ").append(f.getName()).append(" @ ").append(addr).append("  size ").append(f.getBody().getNumAddresses()).append("\n");
                sb.append("// callers:");
                for (Function c : callers) sb.append(' ').append(c.getEntryPoint());
                sb.append("\n// callees:");
                for (Function c : callees) sb.append(' ').append(c.getEntryPoint());
                sb.append("\n// data:");
                for (String d : data) sb.append(' ').append(d);
                sb.append("\n\n");
                DecompileResults res = dec.decompileFunction(f, 60, monitor);
                if (res != null && res.decompileCompleted()) sb.append(res.getDecompiledFunction().getC());
                else sb.append("// decompile failed: ").append(res == null ? "null" : res.getErrorMessage()).append("\n");
                try (PrintWriter pw = w(new File(funcsDir, file))) { pw.print(sb); }

                index.println(addr + "\t" + f.getName() + "\t" + f.getBody().getNumAddresses() + "\t" + callers.size() + "\t" + callees.size() + "\t" + file);
                if (++done % 200 == 0) println("decompiled " + done + " / " + total);
            }
        }

        // strings and who references them
        try (PrintWriter strs = w(new File(out, "strings.tsv"))) {
            strs.println("addr\tfuncs\ttext");
            for (Data d : listing.getDefinedData(true)) {
                if (!d.hasStringValue()) continue;
                TreeSet<String> fs = new TreeSet<>();
                for (Reference r : rm.getReferencesTo(d.getAddress())) {
                    Function f = fm.getFunctionContaining(r.getFromAddress());
                    fs.add(f != null ? f.getEntryPoint().toString() : r.getFromAddress().toString());
                }
                String text = StringDataInstance.getStringDataInstance(d).getStringValue();
                if (text == null) continue;
                strs.println(d.getAddress() + "\t" + String.join(",", fs) + "\t" + text.replace("\t", "\\t").replace("\n", "\\n"));
            }
        }
        dec.dispose();
        println("done: " + done + " functions -> " + out.getAbsolutePath());
    }

    private static PrintWriter w(File f) throws IOException {
        return new PrintWriter(new BufferedWriter(new OutputStreamWriter(new FileOutputStream(f), StandardCharsets.UTF_8)));
    }
}
