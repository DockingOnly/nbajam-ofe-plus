// Applies out/symbols.txt (tools/make_symbols.py) to the program: creates a function at
// every address marked "f" and names it, labels the rest. Run headless as a post-script, or
// from the Script Manager after adding tools/ghidra as a script directory.
//@category NBAJam

import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;

public class ImportSymbols extends GhidraScript {
  @Override
  public void run() throws Exception {
    File file;
    String[] args = getScriptArgs();
    if (args.length > 0) {
      file = new File(args[0]);
    } else {
      file = askFile("symbols.txt from tools/make_symbols.py", "Apply");
    }
    int funcs = 0, labels = 0, renamed = 0;
    try (BufferedReader r = new BufferedReader(new FileReader(file))) {
      String line;
      while ((line = r.readLine()) != null) {
        String[] p = line.trim().split("\\s+");
        if (p.length < 2) continue;
        Address a = toAddr(Long.parseLong(p[0], 16));
        String name = p[1];
        boolean isFunc = p.length < 3 || p[2].equals("f");
        if (isFunc) {
          if (getInstructionAt(a) == null) {
            new DisassembleCommand(a, null, true).applyTo(currentProgram, monitor);
          }
          Function f = getFunctionAt(a);
          if (f == null) {
            f = createFunction(a, name);
            if (f != null) funcs++;
          } else if (!name.startsWith("sub_") || f.getName().startsWith("FUN_")) {
            f.setName(name, SourceType.IMPORTED);
            renamed++;
          }
        } else {
          createLabel(a, name, true, SourceType.IMPORTED);
          labels++;
        }
      }
    }
    println("ImportSymbols: " + funcs + " functions created, " + renamed + " renamed, " + labels + " labels");
  }
}
