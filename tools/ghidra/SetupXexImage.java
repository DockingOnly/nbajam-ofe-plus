// Turns a raw load of out/default.pe (tools/xex_dump: the XEX's memory image, loaded with
// the Binary loader at 0x82000000 as PowerPC:BE:64:A2ALT-32addr) into the PE's sections
// with their names and permissions. Run as a pre-script, before analysis.
//@category NBAJam

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;

public class SetupXexImage extends GhidraScript {
  @Override
  public void run() throws Exception {
    Memory mem = currentProgram.getMemory();
    // The Binary loader leaves the image base at 0; the image starts at the lowest address.
    Address base = mem.getMinAddress();
    MemoryBlock whole = mem.getBlock(base);
    if (whole == null || getByte(base) != 'M' || getByte(base.add(1)) != 'Z') {
      throw new Exception("expected the MZ header of out/default.pe at " + base);
    }
    if (mem.getBlocks().length > 1) {
      println("SetupXexImage: already split into sections, nothing to do");
      return;
    }

    int pe = readLE32(base.add(0x3C));
    int nsec = readLE16(base.add(pe + 6));
    int opt = readLE16(base.add(pe + 20));
    long[] va = new long[nsec];
    long[] size = new long[nsec];
    String[] name = new String[nsec];
    int[] flags = new int[nsec];
    for (int i = 0; i < nsec; i++) {
      Address h = base.add(pe + 24 + opt + i * 40);
      byte[] n = getBytes(h, 8);
      int len = 0;
      while (len < 8 && n[len] != 0) len++;
      name[i] = new String(n, 0, len, "ASCII");
      size[i] = readLE32(h.add(8)) & 0xFFFFFFFFL;
      va[i] = readLE32(h.add(12)) & 0xFFFFFFFFL;
      flags[i] = readLE32(h.add(36));
    }

    whole.setName("HEADER");
    whole.setExecute(false);
    whole.setWrite(false);
    // Split at each section start (sections are in address order), then name and set each.
    for (int i = 0; i < nsec; i++) {
      Address start = base.add(va[i]);
      MemoryBlock b = mem.getBlock(start);
      if (b != null && !b.getStart().equals(start)) {
        mem.split(b, start);
      }
    }
    for (int i = 0; i < nsec; i++) {
      MemoryBlock b = mem.getBlock(base.add(va[i]));
      if (b == null) {
        // .XBLD and .reloc lie past the image the XEX maps; there is nothing to name.
        println(String.format("%-10s %s not in the image, skipped", name[i], base.add(va[i])));
        continue;
      }
      b.setName(name[i]);
      b.setRead(true);
      b.setWrite((flags[i] & 0x80000000) != 0);
      b.setExecute((flags[i] & 0x20000000) != 0);
      println(String.format("%-10s %s size %#x %s%s%s", name[i], b.getStart(), size[i],
          "r", b.isWrite() ? "w" : "-", b.isExecute() ? "x" : "-"));
    }
  }

  private int readLE32(Address a) throws Exception {
    byte[] b = getBytes(a, 4);
    return (b[0] & 0xFF) | ((b[1] & 0xFF) << 8) | ((b[2] & 0xFF) << 16) | ((b[3] & 0xFF) << 24);
  }

  private int readLE16(Address a) throws Exception {
    byte[] b = getBytes(a, 2);
    return (b[0] & 0xFF) | ((b[1] & 0xFF) << 8);
  }
}
