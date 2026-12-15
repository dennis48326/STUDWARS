// Emulated GameCube main memory for code ported straight from the decompile (terrain.c).
//
// The original's data structures (the terrain record, the .ctr file it parses in place, the sweep
// state, its globals) are kept as the console laid them out: one 24 MB big-endian buffer standing for
// 0x80000000..0x81800000, with main.dol's data sections copied in at their addresses. A pointer is a
// 32-bit console address (P<T>), a dereference is a byte-swapping reference (Ref<T>). That lets the
// Ghidra output compile nearly as written, offsets and all.
//
// Element types: float, double, int, uint, short, ushort, char, byte, U4 (a raw word: Ghidra's
// undefined4, copied bit for bit whether it holds a float or an int), and P<...> (a 4-byte pointer).
#pragma once
#include <cstdint>
#include <cstring>
#include <type_traits>
#ifdef _MSC_VER
#include <stdlib.h>
#define LSW_BSWAP32 _byteswap_ulong
#define LSW_BSWAP64 _byteswap_uint64
#else
#define LSW_BSWAP32 __builtin_bswap32
#define LSW_BSWAP64 __builtin_bswap64
#endif

namespace lsw::gc {

constexpr std::uint32_t kBase = 0x80000000u;
constexpr std::uint32_t kSize = 0x01800000u;
extern std::uint8_t* g_ram;  // kSize bytes; address kBase + i = g_ram[i]

[[noreturn]] void BadAddress(std::uint32_t a, unsigned size);
inline std::uint8_t* host(std::uint32_t a, unsigned size) {
  if (a - kBase > kSize - size) BadAddress(a, size);
  return g_ram + (a - kBase);
}

inline std::uint32_t bswap32(std::uint32_t v) { return LSW_BSWAP32(v); }

template <class T> struct Ref;

// A raw 32-bit word (Ghidra's undefined4).
struct U4 {
  std::uint32_t bits = 0;
  U4() = default;
  U4(int v) : bits(static_cast<std::uint32_t>(v)) {}
  U4(unsigned v) : bits(v) {}
  U4(long v) : bits(static_cast<std::uint32_t>(v)) {}
  U4(unsigned long v) : bits(static_cast<std::uint32_t>(v)) {}
  U4(float f) { std::memcpy(&bits, &f, 4); }
  operator std::uint32_t() const { return bits; }
  explicit operator int() const { return static_cast<int>(bits); }
  explicit operator float() const { float f; std::memcpy(&f, &bits, 4); return f; }
  explicit operator short() const { return static_cast<short>(bits); }
  template <class T> U4(const Ref<T>& r);
};

template <class T> struct P;
template <class T> struct is_ptr : std::false_type {};
template <class T> struct is_ptr<P<T>> : std::true_type {};

// Raw access by type (big-endian in memory).
template <class T> inline T load(std::uint32_t a) {
  if constexpr (sizeof(T) == 1) {
    T v; std::memcpy(&v, host(a, 1), 1); return v;
  } else if constexpr (sizeof(T) == 2) {
    std::uint16_t r; std::memcpy(&r, host(a, 2), 2); r = static_cast<std::uint16_t>((r >> 8) | (r << 8));
    T v; std::memcpy(&v, &r, 2); return v;
  } else if constexpr (sizeof(T) == 4) {
    std::uint32_t r; std::memcpy(&r, host(a, 4), 4); r = bswap32(r);
    T v; std::memcpy(&v, &r, 4); return v;
  } else {
    static_assert(sizeof(T) == 8);
    std::uint64_t r; std::memcpy(&r, host(a, 8), 8); r = LSW_BSWAP64(r);
    T v; std::memcpy(&v, &r, 8); return v;
  }
}
template <class T> inline void store(std::uint32_t a, T v) {
  if constexpr (sizeof(T) == 1) {
    std::memcpy(host(a, 1), &v, 1);
  } else if constexpr (sizeof(T) == 2) {
    std::uint16_t r; std::memcpy(&r, &v, 2); r = static_cast<std::uint16_t>((r >> 8) | (r << 8));
    std::memcpy(host(a, 2), &r, 2);
  } else if constexpr (sizeof(T) == 4) {
    std::uint32_t r; std::memcpy(&r, &v, 4); r = bswap32(r); std::memcpy(host(a, 4), &r, 4);
  } else {
    std::uint64_t r; std::memcpy(&r, &v, 8); r = LSW_BSWAP64(r); std::memcpy(host(a, 8), &r, 8);
  }
}

template <> struct Ref<U4>;  // (specialised below; declared before Ref<T> names it)

// A reference to a T in console memory.
template <class T> struct Ref {
  std::uint32_t a;
  operator T() const { return load<T>(a); }
  T get() const { return load<T>(a); }
  // (float) on a word Ghidra typed as an int is a reinterpretation (the word holds a float).
  template <class X, class = std::enable_if_t<std::is_same_v<X, float> && std::is_integral_v<T> && sizeof(T) == 4>>
  explicit operator X() const { return load<float>(a); }
  Ref& operator=(T v) { store<T>(a, v); return *this; }
  Ref& operator=(const Ref& o) { store<T>(a, o.get()); return *this; }
  template <class U, class = std::enable_if_t<!std::is_same_v<U, T> && !std::is_same_v<U, U4>>>
  Ref& operator=(const Ref<U>& o) { store<T>(a, static_cast<T>(o.get())); return *this; }
  // Ghidra prints a conversion as a cast; a float stored into an int-typed word with no cast, or a raw
  // word into a float, is a bit copy (the slot really holds that type).
  template <class X = T, class = std::enable_if_t<std::is_integral_v<X> && sizeof(X) == 4>>
  Ref& operator=(float f) { store<float>(a, f); return *this; }
  template <class X = T, class = std::enable_if_t<sizeof(X) == 4>>
  Ref& operator=(U4 v) { store<std::uint32_t>(a, v.bits); return *this; }
  template <class R, class = std::enable_if_t<std::is_same_v<R, Ref<U4>> && sizeof(T) == 4>>
  Ref& operator=(const R& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  template <class V> Ref& operator+=(V v) { return *this = static_cast<T>(get() + v); }
  template <class V> Ref& operator-=(V v) { return *this = static_cast<T>(get() - v); }
  template <class V> Ref& operator*=(V v) { return *this = static_cast<T>(get() * v); }
  template <class V> Ref& operator/=(V v) { return *this = static_cast<T>(get() / v); }
  template <class V> Ref& operator|=(V v) { return *this = static_cast<T>(get() | v); }
  template <class V> Ref& operator&=(V v) { return *this = static_cast<T>(get() & v); }
  template <class V> Ref& operator^=(V v) { return *this = static_cast<T>(get() ^ v); }
  Ref& operator++() { return *this = static_cast<T>(get() + 1); }
  Ref& operator--() { return *this = static_cast<T>(get() - 1); }
  T operator++(int) { T v = get(); *this = static_cast<T>(v + 1); return v; }
  T operator--(int) { T v = get(); *this = static_cast<T>(v - 1); return v; }
  P<T> operator&() const;
};

// U4 references: reads as the raw word; writes take int / uint / float (bits) / U4.
template <> struct Ref<U4> {
  std::uint32_t a;
  U4 get() const { U4 u; u.bits = load<std::uint32_t>(a); return u; }
  operator U4() const { return get(); }
  operator std::uint32_t() const { return load<std::uint32_t>(a); }
  explicit operator int() const { return static_cast<int>(load<std::uint32_t>(a)); }
  explicit operator float() const { return load<float>(a); }
  Ref& operator=(U4 v) { store<std::uint32_t>(a, v.bits); return *this; }
  Ref& operator=(const Ref& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  Ref& operator=(int v) { store<std::uint32_t>(a, static_cast<std::uint32_t>(v)); return *this; }
  Ref& operator=(unsigned v) { store<std::uint32_t>(a, v); return *this; }
  Ref& operator=(float v) { store<float>(a, v); return *this; }
  Ref& operator=(const Ref<float>& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  Ref& operator=(const Ref<int>& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  Ref& operator=(const Ref<unsigned>& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  template <class T> Ref& operator=(P<T> p);
  template <class T> Ref& operator=(const Ref<P<T>>& p) { store<std::uint32_t>(a, load<std::uint32_t>(p.a)); return *this; }
  P<U4> operator&() const;
  template <class T> operator P<T>() const { P<T> p; p.a = load<std::uint32_t>(a); return p; }
};

// A pointer into console memory (a console address; 0 = null).
template <class T> struct P {
  std::uint32_t a = 0;
  P() = default;
  P(int v) : a(static_cast<std::uint32_t>(v)) {}
  P(unsigned v) : a(v) {}
  // A word read from memory used as a pointer (Ghidra types some pointer fields as float / U4).
  template <class U, class = std::enable_if_t<sizeof(U) == 4>>
  explicit P(const Ref<U>& r) : a(load<std::uint32_t>(r.a)) {}
  template <class U, class = std::enable_if_t<sizeof(U) == 4>>
  P& operator=(const Ref<U>& r) { a = load<std::uint32_t>(r.a); return *this; }
  // ... and a pointer kept in a float slot (bit for bit).
  explicit operator float() const { float f; std::memcpy(&f, &a, 4); return f; }
  explicit P(long v) : a(static_cast<std::uint32_t>(v)) {}
  explicit P(unsigned long v) : a(static_cast<std::uint32_t>(v)) {}
  P(U4 v) : a(v.bits) {}
  template <class U> P(P<U> o) : a(o.a) {}  // console pointers convert freely (C casts in the decompile)
  Ref<T> operator*() const { return Ref<T>{a}; }
  Ref<T> operator[](int i) const { return Ref<T>{a + static_cast<std::uint32_t>(i) * static_cast<std::uint32_t>(sizeof(T))}; }
  P operator+(int i) const { P p; p.a = a + static_cast<std::uint32_t>(i) * static_cast<std::uint32_t>(sizeof(T)); return p; }
  P operator-(int i) const { P p; p.a = a - static_cast<std::uint32_t>(i) * static_cast<std::uint32_t>(sizeof(T)); return p; }
  int operator-(P o) const { return static_cast<int>(a - o.a) / static_cast<int>(sizeof(T)); }
  P& operator+=(int i) { a += static_cast<std::uint32_t>(i) * static_cast<std::uint32_t>(sizeof(T)); return *this; }
  P& operator-=(int i) { a -= static_cast<std::uint32_t>(i) * static_cast<std::uint32_t>(sizeof(T)); return *this; }
  P& operator++() { a += sizeof(T); return *this; }
  P& operator--() { a -= sizeof(T); return *this; }
  P operator++(int) { P o = *this; a += sizeof(T); return o; }
  P operator--(int) { P o = *this; a -= sizeof(T); return o; }
  explicit operator int() const { return static_cast<int>(a); }
  explicit operator unsigned() const { return a; }
  explicit operator bool() const { return a != 0; }
  operator U4() const { U4 u; u.bits = a; return u; }
  template <class U> bool operator==(P<U> o) const { return a == o.a; }
  template <class U> bool operator!=(P<U> o) const { return a != o.a; }
  template <class U> bool operator<(P<U> o) const { return a < o.a; }
  template <class U> bool operator<=(P<U> o) const { return a <= o.a; }
  template <class U> bool operator>(P<U> o) const { return a > o.a; }
  template <class U> bool operator>=(P<U> o) const { return a >= o.a; }
  template <class U> bool operator<(const Ref<P<U>>& o) const { return a < o.get().a; }
  template <class U> bool operator<=(const Ref<P<U>>& o) const { return a <= o.get().a; }
  template <class U> bool operator>(const Ref<P<U>>& o) const { return a > o.get().a; }
  template <class U> bool operator>=(const Ref<P<U>>& o) const { return a >= o.get().a; }
  template <class U> bool operator==(const Ref<P<U>>& o) const { return a == o.get().a; }
  template <class U> bool operator!=(const Ref<P<U>>& o) const { return a != o.get().a; }
};
static_assert(sizeof(P<int>) == 4);

// A reference to a pointer: acts as the pointer.
template <class T> struct Ref<P<T>> {
  std::uint32_t a;
  P<T> get() const { P<T> p; p.a = load<std::uint32_t>(a); return p; }
  operator P<T>() const { return get(); }
  template <class U> operator P<U>() const { P<U> p; p.a = load<std::uint32_t>(a); return p; }
  operator U4() const { U4 u; u.bits = load<std::uint32_t>(a); return u; }
  explicit operator int() const { return static_cast<int>(load<std::uint32_t>(a)); }
  explicit operator unsigned() const { return load<std::uint32_t>(a); }
  explicit operator bool() const { return load<std::uint32_t>(a) != 0; }
  Ref& operator=(P<T> p) { store<std::uint32_t>(a, p.a); return *this; }
  template <class U> Ref& operator=(P<U> p) { store<std::uint32_t>(a, p.a); return *this; }
  Ref& operator=(const Ref& o) { store<std::uint32_t>(a, load<std::uint32_t>(o.a)); return *this; }
  Ref<T> operator*() const { return *get(); }
  Ref<T> operator[](int i) const { return get()[i]; }
  P<T> operator+(int i) const { return get() + i; }
  P<T> operator-(int i) const { return get() - i; }
  Ref& operator+=(int i) { return *this = get() + i; }
  Ref& operator-=(int i) { return *this = get() - i; }
  template <class U> bool operator==(P<U> o) const { return get().a == o.a; }
  template <class U> bool operator!=(P<U> o) const { return get().a != o.a; }
  P<P<T>> operator&() const;
};

template <class T> inline U4::U4(const Ref<T>& r) {
  if constexpr (sizeof(T) == 4) bits = load<std::uint32_t>(r.a);  // a word: bit for bit
  else bits = static_cast<std::uint32_t>(static_cast<int>(r.get()));
}
template <class T> inline P<T> Ref<T>::operator&() const { P<T> p; p.a = a; return p; }
inline P<U4> Ref<U4>::operator&() const { P<U4> p; p.a = a; return p; }
template <class T> inline P<P<T>> Ref<P<T>>::operator&() const { P<P<T>> p; p.a = a; return p; }
template <class T> inline Ref<U4>& Ref<U4>::operator=(P<T> p) { store<std::uint32_t>(a, p.a); return *this; }

template <class T> inline P<T> at(std::uint32_t a) { P<T> p; p.a = a; return p; }
template <class T> inline Ref<T> mem(std::uint32_t a) { return Ref<T>{a}; }

// Loads main.dol's text / data sections (from the disc) into memory and clears the bss (once).
bool InitMemory();
bool MemoryReady();

// An emulated C stack frame for locals whose address the decompiled code takes (RAII).
extern std::uint32_t g_stackTop;
struct GcFrame {
  std::uint32_t top, size;
  explicit GcFrame(std::uint32_t n) : top(g_stackTop), size((n + 15u) & ~15u) { g_stackTop -= size; }
  ~GcFrame() { g_stackTop += size; }
  // The frame's lowest address: its locals are base() + k. (top is the frame's END, one past it: the
  // decompiled code addresses its locals as top - k.)
  std::uint32_t base() const { return top - size; }
  GcFrame(const GcFrame&) = delete;
  GcFrame& operator=(const GcFrame&) = delete;
};

// A bump heap above the dol's bss for the ported code's allocations (numem_80006F74 stand-in).
std::uint32_t Alloc(std::uint32_t size, std::uint32_t align = 32);

}  // namespace lsw::gc
