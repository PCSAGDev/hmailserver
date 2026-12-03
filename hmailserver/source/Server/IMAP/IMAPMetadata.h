// PCS IMAP METADATA (RFC 5464). Pure protocol code, also tested without a service.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <set>
#include <stdexcept>
#include <cstdint>
#include <limits>

namespace HM { namespace Metadata {
static const size_t MaxValue = 65536;
static const size_t MaxCommand = 1048576;
static const size_t MaxEntries = 128;
struct Token {
   enum Kind { Atom, Text, Open, Close } kind;
   std::string value;
};
struct Wire {
   enum State { Complete, Literal, Line, Bad, TooLarge } state = Bad;
   size_t bytes = 0;
   std::vector<Token> tokens;
};
inline std::string Lower(std::string s) {
   for (auto &c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
   return s;
}
inline bool Number(const std::string &s, uint32_t &n) {
   if (s.empty()) return false;
   uint64_t value = 0;
   for (unsigned char c : s) {
      if (c < '0' || c > '9') return false;
      value = value * 10 + c - '0';
      if (value > UINT32_MAX) return false;
   }
   n = static_cast<uint32_t>(value); return true;
}
inline Wire ParseWire(const std::string &s) {
   Wire out;
   if (s.size() > MaxCommand) { out.state = Wire::TooLarge; return out; }
   size_t i = 0;
   bool separator = true;
   while (i < s.size()) {
      unsigned char c = s[i];
      if (c == ' ') { ++i; separator = true; continue; }
      if (c == '\r' && i + 1 < s.size() && s[i+1] == '\n') {
         if (i + 2 == s.size()) out.state = Wire::Complete;
         return out;
      }
      if (c == '(' || c == ')') {
         out.tokens.push_back({c == '(' ? Token::Open : Token::Close, {}});
         ++i; separator = c == '('; continue;
      }
      if (!separator) return out;
      if (c == '"') {
         std::string value; bool closed = false; ++i;
         while (i < s.size()) {
            c = s[i++];
            if (c == '"') { closed = true; break; }
            if (c == '\\') {
               if (i == s.size() || (s[i] != '\\' && s[i] != '"')) return out;
               c = s[i++];
            }
            if (c == 0 || c == '\r' || c == '\n') return out;
            value += static_cast<char>(c);
         }
         if (!closed) return out;
         out.tokens.push_back({Token::Text, value});
      } else if (c == '{' || (c == '~' && i+1 < s.size() && s[i+1] == '{')) {
         bool binary = c == '~';
         if (binary) ++i;
         size_t start = ++i, end = s.find('}', start);
         if (end == std::string::npos || s.substr(end+1, 2) != "\r\n") return out;
         uint32_t length;
         if (!Number(s.substr(start, end-start), length)) return out;
         if (length > MaxValue || end + 3 + length > MaxCommand) {
            out.state = Wire::TooLarge; return out;
         }
         i = end+3;
         if (s.size() == i) { out.state = Wire::Literal; out.bytes = length; return out; }
         if (s.size()-i < length) { out.state = Wire::Bad; return out; }
         std::string value = s.substr(i, length);
         if (!binary && value.find('\0') != std::string::npos) return out;
         out.tokens.push_back({Token::Text, value}); i += length;
      } else {
         size_t start = i;
         while (i < s.size() && s[i] != ' ' && s[i] != '(' && s[i] != ')' && s[i] != '\r') {
            c = s[i++];
            if (c <= 0x20 || c >= 0x7f || c == '{' || c == '"' || c == '\\' || c == '%' || c == '*') return out;
         }
         if (i == start) return out;
         out.tokens.push_back({Token::Atom, s.substr(start, i-start)});
      }
      separator = false;
   }
   out.state = Wire::Line; return out;
}
inline bool Entry(std::string &name, bool prefix = false) {
   name = Lower(name);
   if (name.empty() || name.size() > 255 || name.back() == '/' || name.find("//") != std::string::npos) return false;
   for (unsigned char c : name) if (c <= 0x19 || c >= 0x7f || c == '*' || c == '%') return false;
   return (prefix && (name == "/shared" || name == "/private")) ||
      name.compare(0,8,"/shared/") == 0 || name.compare(0,9,"/private/") == 0;
}
struct Change { std::string entry, value; bool remove = false; };
struct Request {
   std::string tag, mailbox;
   bool set = false;
   uint32_t maxsize = UINT32_MAX;
   int depth = 0;
   std::vector<std::string> entries;
   std::vector<Change> changes;
};
inline bool ParseRequest(const std::vector<Token> &t, Request &r) {
   if (t.size() < 4 || t[0].kind != Token::Atom || t[1].kind != Token::Atom) return false;
   r.tag = t[0].value;
   if (r.tag.find('+') != std::string::npos) return false;
   auto command = Lower(t[1].value);
   if (command != "getmetadata" && command != "setmetadata") return false;
   r.set = command == "setmetadata";
   size_t i = 2;
   bool optionsSeen = false;
   auto options = [&]() {
      if (i == t.size() || t[i].kind != Token::Open) return true;
      if (optionsSeen) return false;
      optionsSeen = true; ++i;
      std::set<std::string> names;
      while (i < t.size() && t[i].kind != Token::Close) {
         if (i+1 >= t.size() || t[i].kind != Token::Atom || t[i+1].kind != Token::Atom) return false;
         std::string key = Lower(t[i++].value), value = Lower(t[i++].value);
         if (!names.insert(key).second) return false;
         if (key == "maxsize") { if (!Number(value,r.maxsize)) return false; }
         else if (key == "depth") {
            if (value == "0") r.depth = 0;
            else if (value == "1") r.depth = 1;
            else if (value == "infinity") r.depth = -1;
            else return false;
         } else return false;
      }
      return !names.empty() && i < t.size() && t[i++].kind == Token::Close;
   };
   if (!r.set && !options()) return false;
   if (i == t.size() || (t[i].kind != Token::Text && t[i].kind != Token::Atom)) return false;
   r.mailbox = t[i++].value;
   if (r.mailbox.find('\0') != std::string::npos || r.mailbox.find('\r') != std::string::npos || r.mailbox.find('\n') != std::string::npos) return false;
   // Accept the option placement used by the RFC examples as well as its ABNF.
   if (!r.set && i+1 < t.size() && t[i].kind == Token::Open &&
       (Lower(t[i+1].value) == "maxsize" || Lower(t[i+1].value) == "depth") && !options()) return false;
   bool list = i < t.size() && t[i].kind == Token::Open;
   if (r.set && !list) return false;
   if (list) ++i;
   std::set<std::string> unique;
   while (i < t.size() && t[i].kind != Token::Close) {
      if (t[i].kind != Token::Text && t[i].kind != Token::Atom) return false;
      std::string entry = t[i++].value;
      if (!Entry(entry, !r.set) || !unique.insert(entry).second) return false;
      if (r.set) {
         if (i == t.size()) return false;
         const auto &v = t[i++];
         bool nil = v.kind == Token::Atom && Lower(v.value) == "nil";
         if (!nil && v.kind != Token::Text) return false;
         r.changes.push_back({entry, v.value, nil});
      } else r.entries.push_back(entry);
      if (!list) break;
   }
   if (list && (i == t.size() || t[i++].kind != Token::Close)) return false;
   return i == t.size() && !unique.empty();
}
inline bool Matches(const std::string &entry, const std::string &prefix, int depth) {
   if (entry == prefix) return true;
   if (depth == 0 || entry.compare(0,prefix.size()+1,prefix+"/") != 0) return false;
   return depth < 0 || entry.find('/',prefix.size()+1) == std::string::npos;
}
inline std::string Hex(const std::string &value) {
   static const char digits[] = "0123456789abcdef";
   std::string out; out.reserve(value.size()*2);
   for (unsigned char c : value) { out += digits[c>>4]; out += digits[c&15]; }
   return out;
}
inline std::string Unhex(const std::string &value) {
   if (value.size()%2) throw std::runtime_error("Invalid METADATA storage");
   auto digit = [](char c) -> unsigned {
      if (c >= '0' && c <= '9') return c-'0';
      if (c >= 'a' && c <= 'f') return c-'a'+10;
      throw std::runtime_error("Invalid METADATA storage");
   };
   std::string out;
   for(size_t i=0;i<value.size();i+=2) out += static_cast<char>((digit(value[i])<<4)|digit(value[i+1]));
   return out;
}
inline std::string Quote(const std::string &s) {
   std::string out = "\"";
   for (char c : s) { if(c=='\\' || c=='"') out+='\\'; out+=c; }
   return out+'"';
}
inline std::string Value(const std::string &s) {
   return std::string(s.find('\0') == std::string::npos ? "{" : "~{") + std::to_string(s.size()) + "}\r\n" + s;
}

inline std::string LogPreview(const std::string &value) {
   // Validate UTF-8 before logging. Non-text octets are represented by length only.
   bool text=true;
   for(size_t i=0;i<value.size();) {
      unsigned char c=value[i++];
      if(c<0x80) { if((c<32 && c!=9 && c!=10 && c!=13) || c==127) {text=false;break;} continue; }
      unsigned count=0; uint32_t cp=0, minimum=0;
      if(c>=0xc2 && c<=0xdf) { count=1;cp=c&31;minimum=0x80; }
      else if(c>=0xe0 && c<=0xef) { count=2;cp=c&15;minimum=0x800; }
      else if(c>=0xf0 && c<=0xf4) { count=3;cp=c&7;minimum=0x10000; }
      else {text=false;break;}
      if(i+count>value.size()) {text=false;break;}
      while(count--) { unsigned char d=value[i++]; if((d&0xc0)!=0x80) {text=false;break;} cp=(cp<<6)|(d&63); }
      if(!text || cp<minimum || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff)) {text=false;break;}
   }
   if(!text) return "<binary " + std::to_string(value.size()) + " bytes>";
   size_t length=(std::min)(value.size(),size_t(256));
   while(length<value.size() && length && (static_cast<unsigned char>(value[length])&0xc0)==0x80) --length;
   std::string preview;
   for(size_t i=0;i<length;++i) {
      switch(value[i]) {
      case '\r': preview+="\\r"; break;
      case '\n': preview+="\\n"; break;
      case '\t': preview+="\\t"; break;
      case '\\': preview+="\\\\"; break;
      case '"': preview+="\\\""; break;
      default: preview+=value[i];
      }
   }
   if(length<value.size()) preview+="...[truncated]";
   return "["+std::to_string(value.size())+" bytes] \""+preview+"\"";
}
} }
