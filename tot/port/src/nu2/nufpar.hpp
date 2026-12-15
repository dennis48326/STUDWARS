// nu2api nucore/nufpar.c (port, 8-bit text only): the line / word reader the game's text files go through.
// TOT's line reader 801150CC is LSW1's 80006398 with small changes; its word reader 801156F4 differs (Stud Wars'
// aiscript.cpp has its own reading of LSW1's, not shared).
#pragma once
#include <string>
#include <vector>

namespace tot {

struct NuFPar {
  std::vector<char> data;  // the whole file (the original refills a 0x1000 buffer: same characters)
  std::size_t pos = 0;     // +0x514 (file position)
  std::string name;        // +0x08
  int lineNo = 0;          // +0x50C (the original's line counter: starts at -1, +1 per line start)
  char line[0x200] = {};   // +0x108
  int linePos = 0;         // +0x510 (the word reader's cursor)
  char word[0x200] = {};   // +0x30A
  int mode = 0;            // +0x548 (1 / 2: UTF-16 big / little endian: not ported, logged)
};

// 80115EC0: opens a text file (null when missing). 80115AA4 reads the byte-order mark: UTF-16 files are logged.
NuFPar* NuFParOpen(const char* name);
// 80115E90.
void NuFParClose(NuFPar* p);
// 801150CC: the next line into p->line; its length (0 = end of the file). ';' outside quotes starts a comment;
// a line of nothing but blanks and tabs is carried into the next one (as the original keeps its length).
int NuFParGetLine(NuFPar* p);
// 801156F4: the next word of the line into p->word; its length (0 = none). Blanks, tabs and commas separate;
// quotes group and are dropped; an empty "" ends the search with 0.
int NuFParGetWord(NuFPar* p);
// 801167A8: atof as the game's (sign, digits, '.' digits), on p->word.
float NuFParAtof(const char* s);

}  // namespace tot
