// Lightweight Markdown + LaTeX -> Unicode renderer for Memo's reply panel.
// Produces plain text plus character-style spans so the reply control can apply
// bold/italic/mono/colours without any third-party library.
#pragma once
#include <string>
#include <vector>
#include <algorithm>

struct ReplyStyle {
  bool bold = false;
  bool italic = false;
  bool mono = false;
  bool link = false;
  int px = 10;                 // base font size in 96-dpi pixels (reply is one step smaller than input 12px)
  unsigned int color = 0;      // 0 = default text colour
};

struct ReplySpan {
  int start = 0;
  int len = 0;
  ReplyStyle style;
};

struct RenderedReply {
  std::wstring text;
  std::vector<ReplySpan> spans;
};

static const unsigned int RC_DEFAULT = 0;
static const unsigned int RC_LINK = RGB(17, 102, 204);
static const unsigned int RC_CODE = RGB(150, 40, 20);
static const unsigned int RC_QUOTE = RGB(110, 116, 124);
static const unsigned int RC_DIM = RGB(130, 135, 142);
static const unsigned int RC_TABLE_HEAD = RGB(30, 60, 120);

struct ReplyBuilder {
  std::wstring text;
  std::vector<ReplySpan> spans;
  void add(const std::wstring& s, const ReplyStyle& st) {
    if (s.empty()) return;
    // RichEdit needs CRLF paragraph marks; a lone LF is a soft break that is
    // dropped when the selection is copied to the clipboard as plain text.
    std::wstring t;
    t.reserve(s.size() + 8);
    for (wchar_t c : s) {
      if (c == L'\r') continue;
      if (c == L'\n') t += L"\r\n";
      else t += c;
    }
    if (t.empty()) return;
    const int start = static_cast<int>(text.size());
    text += t;
    if (!spans.empty()) {
      ReplySpan& last = spans.back();
      const ReplyStyle& ls = last.style;
      if (last.start + last.len == start && ls.bold == st.bold && ls.italic == st.italic && ls.mono == st.mono &&
          ls.link == st.link && ls.px == st.px && ls.color == st.color) {
        last.len += static_cast<int>(t.size());
        return;
      }
    }
    ReplySpan sp;
    sp.start = start;
    sp.len = static_cast<int>(t.size());
    sp.style = st;
    spans.push_back(sp);
  }
};

// ---------------------------------------------------------------- LaTeX (heuristic)

static std::wstring latexConv(const std::wstring& s, size_t& i, bool inGroup);

static std::wstring latexConvFull(const std::wstring& s) {
  size_t i = 0;
  return latexConv(s, i, false);
}

static std::wstring readLatexGroup(const std::wstring& s, size_t& i) {
  // s[i] == '{'
  int depth = 1;
  size_t start = ++i;
  while (i < s.size() && depth > 0) {
    if (s[i] == L'{') depth++;
    else if (s[i] == L'}') depth--;
    if (depth > 0) i++;
  }
  std::wstring g = s.substr(start, i - start);
  if (i < s.size() && s[i] == L'}') i++;
  return g;
}

static std::wstring readLatexArg(const std::wstring& s, size_t& i) {
  while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) i++;
  if (i >= s.size()) return std::wstring();
  if (s[i] == L'{') return readLatexGroup(s, i);
  if (s[i] == L'\\') {
    size_t st = i++;
    while (i < s.size() && iswalpha(static_cast<wint_t>(s[i]))) i++;
    return s.substr(st, i - st);
  }
  std::wstring t(1, s[i]);
  i++;
  return t;
}

static std::wstring mapScript(const std::wstring& s, bool sup) {
  static const std::wstring up = L"\u2070\u00B9\u00B2\u00B3\u2074\u2075\u2076\u2077\u2078\u2079\u207A\u207B\u207C\u207D\u207E\u207F\u2071";
  static const std::wstring lo = L"\u2080\u2081\u2082\u2083\u2084\u2085\u2086\u2087\u2088\u2089\u208A\u208B\u208C\u208D\u208E\u2090\u2091\u2092\u2093\u1D62\u2099";
  const std::wstring& tbl = sup ? up : lo;
  std::wstring out;
  for (wchar_t c : s) {
    int idx = -1;
    if (c >= L'0' && c <= L'9') idx = c - L'0';
    else if (c == L'+') idx = 10;
    else if (c == L'-') idx = 11;
    else if (c == L'=') idx = 12;
    else if (c == L'(') idx = 13;
    else if (c == L')') idx = 14;
    else if (sup) {
      if (c == L'n') idx = 15;
      else if (c == L'i') idx = 16;
    } else {
      if (c == L'a') idx = 15;
      else if (c == L'e') idx = 16;
      else if (c == L'o') idx = 17;
      else if (c == L'x') idx = 18;
      else if (c == L'i') idx = 19;
      else if (c == L'n') idx = 20;
    }
    if (idx < 0 || idx >= static_cast<int>(tbl.size())) return std::wstring();
    out.push_back(tbl[static_cast<size_t>(idx)]);
  }
  return out;
}

static std::wstring latexSymbol(const std::wstring& cmd) {
  struct Ent { const wchar_t* name; const wchar_t* sym; };
  static const Ent tab[] = {
      {L"alpha", L"\u03B1"}, {L"beta", L"\u03B2"}, {L"gamma", L"\u03B3"}, {L"delta", L"\u03B4"},
      {L"epsilon", L"\u03B5"}, {L"varepsilon", L"\u03B5"}, {L"zeta", L"\u03B6"}, {L"eta", L"\u03B7"},
      {L"theta", L"\u03B8"}, {L"vartheta", L"\u03D1"}, {L"iota", L"\u03B9"}, {L"kappa", L"\u03BA"},
      {L"lambda", L"\u03BB"}, {L"mu", L"\u03BC"}, {L"nu", L"\u03BD"}, {L"xi", L"\u03BE"},
      {L"omicron", L"\u03BF"}, {L"pi", L"\u03C0"}, {L"rho", L"\u03C1"}, {L"sigma", L"\u03C3"},
      {L"tau", L"\u03C4"}, {L"upsilon", L"\u03C5"}, {L"phi", L"\u03C6"}, {L"varphi", L"\u03C6"},
      {L"chi", L"\u03C7"}, {L"psi", L"\u03C8"}, {L"omega", L"\u03C9"}, {L"Gamma", L"\u0393"},
      {L"Delta", L"\u0394"}, {L"Theta", L"\u0398"}, {L"Lambda", L"\u039B"}, {L"Xi", L"\u039E"},
      {L"Pi", L"\u03A0"}, {L"Sigma", L"\u03A3"}, {L"Phi", L"\u03A6"}, {L"Psi", L"\u03A8"},
      {L"Omega", L"\u03A9"}, {L"cdot", L"\u00B7"}, {L"times", L"\u00D7"}, {L"div", L"\u00F7"},
      {L"pm", L"\u00B1"}, {L"mp", L"\u2213"}, {L"le", L"\u2264"}, {L"leq", L"\u2264"},
      {L"ge", L"\u2265"}, {L"geq", L"\u2265"}, {L"ne", L"\u2260"}, {L"neq", L"\u2260"},
      {L"approx", L"\u2248"}, {L"equiv", L"\u2261"}, {L"sim", L"\u223C"}, {L"propto", L"\u221D"},
      {L"to", L"\u2192"}, {L"rightarrow", L"\u2192"}, {L"leftarrow", L"\u2190"}, {L"gets", L"\u2190"},
      {L"Rightarrow", L"\u21D2"}, {L"Leftarrow", L"\u21D0"}, {L"leftrightarrow", L"\u2194"},
      {L"infty", L"\u221E"}, {L"partial", L"\u2202"}, {L"nabla", L"\u2207"}, {L"sum", L"\u2211"},
      {L"prod", L"\u220F"}, {L"int", L"\u222B"}, {L"iint", L"\u222C"}, {L"oint", L"\u222E"},
      {L"in", L"\u2208"}, {L"notin", L"\u2209"}, {L"subset", L"\u2282"}, {L"subseteq", L"\u2286"},
      {L"supset", L"\u2283"}, {L"cup", L"\u222A"}, {L"cap", L"\u2229"}, {L"forall", L"\u2200"},
      {L"exists", L"\u2203"}, {L"emptyset", L"\u2205"}, {L"varnothing", L"\u2205"}, {L"circ", L"\u2218"},
      {L"degree", L"\u00B0"}, {L"cdots", L"\u22EF"}, {L"ldots", L"\u2026"}, {L"dots", L"\u2026"},
      {L"angle", L"\u2220"}, {L"perp", L"\u22A5"}, {L"parallel", L"\u2225"}, {L"therefore", L"\u2234"},
      {L"because", L"\u2235"}, {L"langle", L"\u27E8"}, {L"rangle", L"\u27E9"}, {L"sin", L"sin"},
      {L"cos", L"cos"}, {L"tan", L"tan"}, {L"log", L"log"}, {L"ln", L"ln"}, {L"exp", L"exp"},
      {L"lim", L"lim"}, {L"max", L"max"}, {L"min", L"min"}, {L"det", L"det"},
  };
  for (const auto& e : tab) {
    if (cmd == e.name) return std::wstring(e.sym);
  }
  return std::wstring();
}

static std::wstring latexConv(const std::wstring& s, size_t& i, bool inGroup) {
  std::wstring out;
  while (i < s.size()) {
    wchar_t c = s[i];
    if (c == L'}') {
      i++;
      if (inGroup) break;
      continue;
    }
    if (c == L'{') {
      std::wstring g = readLatexGroup(s, i);
      out += latexConvFull(g);
      continue;
    }
    if (c == L'\\') {
      i++;
      if (i >= s.size()) break;
      wchar_t n = s[i];
      if (iswalpha(static_cast<wint_t>(n))) {
        size_t st = i;
        while (i < s.size() && iswalpha(static_cast<wint_t>(s[i]))) i++;
        std::wstring cmd = s.substr(st, i - st);
        if (cmd == L"frac") {
          std::wstring a = readLatexArg(s, i);
          std::wstring b = readLatexArg(s, i);
          out += L"(" + latexConvFull(a) + L")/(" + latexConvFull(b) + L")";
        } else if (cmd == L"sqrt") {
          std::wstring a = readLatexArg(s, i);
          out += L"\u221A(" + latexConvFull(a) + L")";
        } else if (cmd == L"text" || cmd == L"mathrm" || cmd == L"mathbf" || cmd == L"textbf" ||
                   cmd == L"mathbb" || cmd == L"mathcal" || cmd == L"operatorname" || cmd == L"boldsymbol" ||
                   cmd == L"mathfrak" || cmd == L"mathsf" || cmd == L"texttt" || cmd == L"rm" || cmd == L"bf" ||
                   cmd == L"it") {
          std::wstring a = readLatexArg(s, i);
          out += latexConvFull(a);
        } else if (cmd == L"left" || cmd == L"right" || cmd == L"big" || cmd == L"Big" || cmd == L"bigg" ||
                   cmd == L"Bigg" || cmd == L"displaystyle" || cmd == L"textstyle" || cmd == L"limits" ||
                   cmd == L"nolimits") {
          // sizing/delimiter modifiers: drop
        } else if (cmd == L"begin" || cmd == L"end") {
          readLatexArg(s, i);
        } else if (cmd == L"quad") {
          out += L"  ";
        } else if (cmd == L"qquad") {
          out += L"    ";
        } else {
          std::wstring sym = latexSymbol(cmd);
          out += sym.empty() ? cmd : sym;
        }
        continue;
      }
      // escaped punctuation / spacing
      if (n == L',' || n == L';' || n == L':' || n == L'!' || n == L' ') out += L" ";
      else if (n == L'\\') out += L"; ";
      else if (n == L'{' || n == L'}' || n == L'%' || n == L'$' || n == L'&' || n == L'#' || n == L'_') {
        out.push_back(n);
        i++;
      } else {
        out.push_back(n);
        i++;
      }
      continue;
    }
    if (c == L'^' || c == L'_') {
      const wchar_t op = c;
      i++;
      while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) i++;
      std::wstring a = readLatexArg(s, i);
      std::wstring conv = latexConvFull(a);
      std::wstring mapped = mapScript(conv, op == L'^');
      if (!mapped.empty()) out += mapped;
      else out += (op == L'^' ? L"^(" : L"_(") + conv + L")";
      continue;
    }
    if (c == L'&' || c == L'~') {
      out += L" ";
      i++;
      continue;
    }
    out.push_back(c);
    i++;
  }
  return out;
}

static std::wstring latexToUnicode(const std::wstring& s) {
  // trim surrounding whitespace and convert
  size_t l = 0, r = s.size();
  while (l < r && (s[l] == L' ' || s[l] == L'\t' || s[l] == L'\r' || s[l] == L'\n')) l++;
  while (r > l && (s[r - 1] == L' ' || s[r - 1] == L'\t' || s[r - 1] == L'\r' || s[r - 1] == L'\n')) r--;
  std::wstring conv = latexConvFull(s.substr(l, r - l));
  // collapse runs of spaces
  std::wstring o;
  bool prevSpace = false;
  for (wchar_t c : conv) {
    if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if (c == L' ') {
      if (prevSpace) continue;
      prevSpace = true;
    } else {
      prevSpace = false;
    }
    o.push_back(c);
  }
  return o;
}

// ---------------------------------------------------------------- Markdown

static void renderInline(ReplyBuilder& b, const std::wstring& s, ReplyStyle base, int depth) {
  if (depth > 6) {
    b.add(s, base);
    return;
  }
  std::wstring cur;
  auto flush = [&]() {
    if (!cur.empty()) {
      b.add(cur, base);
      cur.clear();
    }
  };
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const wchar_t c = s[i];
    if (c == L'\\' && i + 1 < n &&
        wcschr(L"\\`*_{}[]()#+-.!~$|", s[i + 1]) != nullptr) {
      cur += s[i + 1];
      i += 2;
      continue;
    }
    if (c == L'`') {
      size_t e = s.find(L'`', i + 1);
      if (e != std::wstring::npos) {
        flush();
        ReplyStyle st = base;
        st.mono = true;
        st.color = RC_CODE;
        b.add(s.substr(i + 1, e - i - 1), st);
        i = e + 1;
        continue;
      }
      cur += c;
      i++;
      continue;
    }
    if (c == L'$') {
      const bool dbl = (i + 1 < n && s[i + 1] == L'$');
      const std::wstring delim = dbl ? L"$$" : L"$";
      const size_t start = i + delim.size();
      const size_t e = s.find(delim, start);
      if (e != std::wstring::npos && e > start) {
        flush();
        ReplyStyle st = base;
        b.add(latexToUnicode(s.substr(start, e - start)), st);
        i = e + delim.size();
        continue;
      }
      cur += c;
      i++;
      continue;
    }
    if (((c == L'*' && i + 1 < n && s[i + 1] == L'*') || (c == L'_' && i + 1 < n && s[i + 1] == L'_'))) {
      const std::wstring mk = s.substr(i, 2);
      const size_t e = s.find(mk, i + 2);
      if (e != std::wstring::npos && e > i + 2) {
        flush();
        ReplyStyle st = base;
        st.bold = true;
        renderInline(b, s.substr(i + 2, e - i - 2), st, depth + 1);
        i = e + 2;
        continue;
      }
    }
    if (c == L'~' && i + 1 < n && s[i + 1] == L'~') {
      const size_t e = s.find(L"~~", i + 2);
      if (e != std::wstring::npos && e > i + 2) {
        flush();
        ReplyStyle st = base;
        st.color = RC_DIM;
        st.italic = true;
        renderInline(b, s.substr(i + 2, e - i - 2), st, depth + 1);
        i = e + 2;
        continue;
      }
    }
    if (c == L'*' || c == L'_') {
      const size_t e = s.find(c, i + 1);
      if (e != std::wstring::npos && e > i + 1 && s[i + 1] != L' ' && s[e - 1] != L' ') {
        flush();
        ReplyStyle st = base;
        st.italic = true;
        renderInline(b, s.substr(i + 1, e - i - 1), st, depth + 1);
        i = e + 1;
        continue;
      }
      cur += c;
      i++;
      continue;
    }
    if (c == L'[') {
      const size_t rb = s.find(L']', i + 1);
      if (rb != std::wstring::npos && rb + 1 < n && s[rb + 1] == L'(') {
        const size_t rp = s.find(L')', rb + 2);
        if (rp != std::wstring::npos) {
          flush();
          const std::wstring txt = s.substr(i + 1, rb - i - 1);
          const std::wstring url = s.substr(rb + 2, rp - rb - 2);
          ReplyStyle st = base;
          st.link = true;
          st.color = RC_LINK;
          renderInline(b, txt, st, depth + 1);
          if (!url.empty() && url != txt) {
            ReplyStyle st2 = base;
            st2.color = RC_DIM;
            b.add(L" (" + url + L")", st2);
          }
          i = rp + 1;
          continue;
        }
      }
      cur += c;
      i++;
      continue;
    }
    if (c == L'<' && i + 1 < n) {
      // drop simple HTML tags like <br> / </b>
      const size_t e = s.find(L'>', i + 1);
      if (e != std::wstring::npos && e - i <= 24) {
        const std::wstring tag = s.substr(i + 1, e - i - 1);
        bool tagLike = !tag.empty();
        for (wchar_t tc : tag) {
          if (!(iswalnum(static_cast<wint_t>(tc)) || tc == L'/' || tc == L' ' || tc == L'=' || tc == L'"' ||
                tc == L'-')) {
            tagLike = false;
            break;
          }
        }
        if (tagLike) {
          if (tag == L"br" || tag == L"br/" || tag == L"br /") cur += L"\n";
          i = e + 1;
          continue;
        }
      }
    }
    cur += c;
    i++;
  }
  flush();
}

static void trimWsInPlace(std::wstring& s) {
  size_t l = 0, r = s.size();
  while (l < r && (s[l] == L' ' || s[l] == L'\t')) l++;
  while (r > l && (s[r - 1] == L' ' || s[r - 1] == L'\t')) r--;
  s = s.substr(l, r - l);
}

static bool isTableSeparatorLine(const std::wstring& s) {
  bool dash = false;
  for (wchar_t c : s) {
    if (c == L'-') dash = true;
    else if (c != L'|' && c != L':' && c != L' ' && c != L'\t') return false;
  }
  return dash;
}

static RenderedReply renderMarkdown(const std::wstring& md) {
  ReplyBuilder b;
  std::vector<std::wstring> lines;
  {
    size_t start = 0;
    for (;;) {
      size_t p = md.find(L'\n', start);
      if (p == std::wstring::npos) p = md.size();
      std::wstring ln = md.substr(start, p - start);
      if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
      lines.push_back(ln);
      if (p >= md.size()) break;
      start = p + 1;
    }
  }
  auto ltrim = [](std::wstring s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) i++;
    return s.substr(i);
  };
  auto trim = [](std::wstring s) {
    trimWsInPlace(s);
    return s;
  };
  ReplyStyle base;
  bool inCode = false;
  bool inMath = false;
  std::wstring mathAcc;
  bool lastBlank = false;

  for (size_t li = 0; li < lines.size(); li++) {
    const std::wstring& line = lines[li];
    const std::wstring t = ltrim(line);
    const std::wstring tt = trim(line);

    if (inCode) {
      if (tt.compare(0, 3, L"```") == 0) {
        inCode = false;
        continue;
      }
      ReplyStyle st = base;
      st.mono = true;
      st.color = RGB(40, 44, 52);
      b.add(line + L"\n", st);
      lastBlank = false;
      continue;
    }
    if (inMath) {
      const size_t e = tt.find(L"$$");
      if (e != std::wstring::npos) {
        mathAcc += L" " + tt.substr(0, e);
        ReplyStyle st = base;
        b.add(L"  " + latexToUnicode(mathAcc) + L"\n", st);
        inMath = false;
        mathAcc.clear();
        lastBlank = false;
        continue;
      }
      mathAcc += L" " + line;
      continue;
    }
    if (tt.compare(0, 3, L"```") == 0) {
      inCode = true;
      lastBlank = false;
      continue;
    }
    if (tt.compare(0, 2, L"$$") == 0) {
      const std::wstring rest = tt.substr(2);
      const size_t e = rest.find(L"$$");
      if (e != std::wstring::npos) {
        ReplyStyle st = base;
        b.add(L"  " + latexToUnicode(rest.substr(0, e)) + L"\n", st);
        lastBlank = false;
        continue;
      }
      inMath = true;
      mathAcc = rest;
      continue;
    }
    if (tt.empty()) {
      if (!lastBlank) b.add(L"\n", base);
      lastBlank = true;
      continue;
    }
    lastBlank = false;

    // horizontal rule
    bool hr = tt.size() >= 3;
    for (wchar_t c : tt) {
      if (c != L'-' && c != L'*' && c != L'_' && c != L' ') {
        hr = false;
        break;
      }
    }
    if (hr) {
      ReplyStyle st = base;
      st.color = RC_DIM;
      b.add(L"\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\n", st);
      continue;
    }

    // heading
    if (!tt.empty() && tt[0] == L'#') {
      size_t h = 0;
      while (h < tt.size() && tt[h] == L'#') h++;
      if (h <= 6 && h < tt.size() && (tt[h] == L' ' || tt[h] == L'\t')) {
        std::wstring rest = trim(tt.substr(h));
        while (!rest.empty() && rest.back() == L'#') rest.pop_back();
        trimWsInPlace(rest);
        ReplyStyle st = base;
        st.bold = true;
        renderInline(b, rest, st, 0);
        b.add(L"\n", base);
        continue;
      }
    }

    // blockquote
    if (!tt.empty() && tt[0] == L'>') {
      size_t q = 0;
      while (q < tt.size() && tt[q] == L'>') q++;
      std::wstring rest = tt.substr(q);
      if (!rest.empty() && (rest[0] == L' ' || rest[0] == L'\t')) rest = rest.substr(1);
      ReplyStyle st = base;
      st.color = RC_QUOTE;
      st.italic = true;
      b.add(L"\u2502 ", st);
      renderInline(b, rest, st, 0);
      b.add(L"\n", base);
      continue;
    }

    // table
    if (!tt.empty() && tt.front() == L'|' && (tt.back() == L'|' || tt.find(L'|', 1) != std::wstring::npos)) {
      if (isTableSeparatorLine(tt)) continue;
      std::wstring inner = tt;
      if (!inner.empty() && inner.front() == L'|') inner.erase(inner.begin());
      if (!inner.empty() && inner.back() == L'|') inner.pop_back();
      const bool header = (li + 1 < lines.size() && isTableSeparatorLine(trim(lines[li + 1])));
      ReplyStyle st = base;
      st.bold = header;
      st.color = header ? RC_TABLE_HEAD : 0;
      std::vector<std::wstring> cells;
      size_t s = 0;
      for (;;) {
        size_t p = inner.find(L'|', s);
        if (p == std::wstring::npos) p = inner.size();
        cells.push_back(trim(inner.substr(s, p - s)));
        if (p >= inner.size()) break;
        s = p + 1;
      }
      for (size_t k = 0; k < cells.size(); k++) {
        if (k) {
          ReplyStyle st2 = base;
          st2.color = RC_DIM;
          b.add(L" \u2502 ", st2);
        }
        renderInline(b, cells[k], st, 0);
      }
      b.add(L"\n", base);
      continue;
    }

    // list
    {
      size_t sp = 0;
      while (sp < line.size() && (line[sp] == L' ' || line[sp] == L'\t')) sp++;
      const std::wstring rest = line.substr(sp);
      std::wstring marker;
      size_t mlen = 0;
      if (rest.size() >= 2 && (rest[0] == L'-' || rest[0] == L'*' || rest[0] == L'+') &&
          (rest[1] == L' ' || rest[1] == L'\t')) {
        marker = L"\u2022 ";
        mlen = 2;
      } else {
        size_t d = 0;
        while (d < rest.size() && rest[d] >= L'0' && rest[d] <= L'9') d++;
        if (d > 0 && d + 1 < rest.size() && (rest[d] == L'.' || rest[d] == L')') &&
            (rest[d + 1] == L' ' || rest[d + 1] == L'\t')) {
          marker = rest.substr(0, d) + L". ";
          mlen = d + 2;
        }
      }
      if (!marker.empty()) {
        std::wstring body = rest.substr(mlen);
        if (body.size() >= 3 && body[0] == L'[' && body[2] == L']' &&
            (body[1] == L' ' || body[1] == L'x' || body[1] == L'X')) {
          marker = (body[1] == L' ') ? L"\u2610 " : L"\u2611 ";
          body = (body.size() > 4 && body[3] == L' ') ? body.substr(4) : body.substr(3);
        }
        std::wstring indent;
        for (size_t k = 0; k < sp && k < 16; k++) indent += (line[k] == L'\t' ? L"  " : L" ");
        ReplyStyle st = base;
        st.color = RGB(120, 125, 135);
        b.add(indent + marker, st);
        renderInline(b, body, base, 0);
        b.add(L"\n", base);
        continue;
      }
    }

    // plain line
    {
      size_t sp = 0;
      while (sp < line.size() && (line[sp] == L' ' || line[sp] == L'\t')) sp++;
      if (sp > 0) {
        std::wstring ind;
        for (size_t k = 0; k < sp && k < 16; k++) ind += L" ";
        b.add(ind, base);
      }
      renderInline(b, line.substr(sp), base, 0);
      b.add(L"\n", base);
    }
  }
  if (inCode) {
    // unbalanced fence: content already emitted
  }
  if (inMath) {
    ReplyStyle st = base;
    b.add(L"  " + latexToUnicode(mathAcc) + L"\n", st);
  }

  RenderedReply rr;
  rr.text = b.text;
  while (!rr.text.empty() && (rr.text.back() == L'\n' || rr.text.back() == L'\r')) rr.text.pop_back();
  const int maxLen = static_cast<int>(rr.text.size());
  for (ReplySpan sp : b.spans) {
    if (sp.start >= maxLen) continue;
    if (sp.start + sp.len > maxLen) sp.len = maxLen - sp.start;
    if (sp.len > 0) rr.spans.push_back(sp);
  }
  return rr;
}
