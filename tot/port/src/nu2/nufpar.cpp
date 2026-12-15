#include "nu2/nufpar.hpp"

#include "nu2/nufile.hpp"
#include "tot/port.hpp"

namespace tot {

NuFPar* NuFParOpen(const char* name) {  // 80115EC0
  const int size = NuFileSize(name);
  if (size < 0) return nullptr;
  auto* p = new NuFPar;
  p->data.resize(std::size_t(size));
  if (size && NuFileLoadBuffer(name, p->data.data(), size) != size) {
    delete p;
    return nullptr;
  }
  p->name = name;
  p->lineNo = -1;
  // 80115AA4: a byte-order mark FFFE / FEFF selects UTF-16 (+0x548); EF BB BF is noted (+0x549) and read as bytes.
  if (size >= 2) {
    const unsigned b0 = static_cast<unsigned char>(p->data[0]), b1 = static_cast<unsigned char>(p->data[1]);
    if ((b0 == 0xFF && b1 == 0xFE) || (b0 == 0xFE && b1 == 0xFF)) {
      p->mode = b0 == 0xFF ? 2 : 1;
      stub_hit(0x80114F0C, "nufpar: UTF-16 text");
    }
  }
  return p;
}

void NuFParClose(NuFPar* p) { delete p; }  // 80115E90

namespace {
int getc_(NuFPar* p) { return p->pos < p->data.size() ? p->data[p->pos++] : 0; }
void skip_(NuFPar* p) {  // (the character after a CR is consumed whatever it is)
  if (p->pos < p->data.size()) ++p->pos;
}
}  // namespace

int NuFParGetLine(NuFPar* p) {  // 801150CC
  if (p->mode) return 0;  // (80114F0C: UTF-16 lines, not ported)
  int n = 0, quote = 0;
  p->linePos = 0;
  ++p->lineNo;
  bool seen = false;
  for (;;) {
    char c = char(getc_(p));
    if (c == '\r' || c == '\n') {
      if (c == '\r') skip_(p);
      if (n != 0 && seen) break;
      seen = false, ++p->lineNo;
      continue;
    }
    if (c == 0) break;
    if (c == '"') {
      quote = 1 - quote;
      p->line[n++ & 0x1FF] = '"';
      seen = true;
      continue;
    }
    if (c == ';' && !quote) {
      if (n != 0 && seen) {  // a comment after text: the rest of the line is skipped and the line ends
        for (;;) {
          c = char(getc_(p));
          if (c == '\n' || c == 0) break;
          if (c == '\r') {
            skip_(p);
            break;
          }
        }
        break;
      }
      for (;;) {  // a comment line: skipped, the line starts again (empty)
        c = char(getc_(p));
        if (c == '\n' || c == 0) break;
        if (c == '\r') {
          skip_(p);
          break;
        }
      }
      n = 0, p->linePos = 0, seen = false, ++p->lineNo;
      continue;
    }
    if (c != ' ' && c != '\t') seen = true;
    p->line[n++ & 0x1FF] = c;
  }
  p->line[n & 0x1FF] = 0;
  return n;
}

int NuFParGetWord(NuFPar* p) {  // 801156F4 (the +0x54C / +0x550 character sets are null: not set by any caller yet)
  if (p->mode) return 0;  // (80115564)
  int n = 0, quote = 0;
  bool sawQuote = false;
  do {
    const char c = p->line[p->linePos & 0x1FF];
    if (c == 0) break;
    if ((c == ' ' || c == '\t' || c == ',') && !quote) {
      if (n != 0) {
        p->word[n & 0x1FF] = 0;
        return n;  // (the separator is left for the next call)
      }
    } else if (c == '"') {
      quote = 1 - quote;
      sawQuote = true;
    } else {
      p->word[n++ & 0x1FF] = c;
    }
    ++p->linePos;
  } while (!sawQuote || quote || n);
  p->word[n & 0x1FF] = 0;
  return n;
}

float NuFParAtof(const char* s) {  // 801167A8 (= LSW1 800077E8: 0 / 1 / -1 / 10 from the constant pool)
  int c = static_cast<signed char>(*s++);
  float v = 0.0f, scale = 1.0f;
  if (c == '-') scale = -1.0f, c = static_cast<signed char>(*s++);
  while (unsigned(c - '0') < 10) v = v * 10.0f + float(c - '0'), c = static_cast<signed char>(*s++);
  if (c == '.') {
    c = static_cast<signed char>(*s);
    while (unsigned(c - '0') < 10) ++s, scale *= 10.0f, v = v * 10.0f + float(c - '0'), c = static_cast<signed char>(*s);
  }
  return v / scale;
}

}  // namespace tot
