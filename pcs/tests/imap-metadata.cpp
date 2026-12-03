#include "../../hmailserver/source/Server/IMAP/IMAPMetadata.h"
#include <iostream>
#include <cstdlib>
using namespace HM::Metadata;
int checks=0;
void check(bool value) { ++checks; if(!value) { std::cerr << "Failed check " << checks << std::endl; std::exit(1); } }
Request request(const std::string &s) {
 auto w=ParseWire(s); Request r; check(w.state==Wire::Complete); check(ParseRequest(w.tokens,r)); return r;
}
int main() {
 auto r=request("a GETMETADATA (DEPTH infinity MAXSIZE 12) INBOX /private\r\n");
 check(r.depth==-1 && r.maxsize==12 && !r.set);
 r=request("a GETMETADATA INBOX (MAXSIZE 0) (/shared/comment /private/comment)\r\n");
 check(r.entries.size()==2 && r.maxsize==0);
 r=request("a SETMETADATA \"\" (/shared/comment \"hello\\\"world\" /private/vendor/pcsag/x NIL)\r\n");
 check(r.set && r.changes.size()==2 && r.changes[1].remove && r.changes[0].value=="hello\"world");
 check(ParseWire("a SETMETADATA INBOX (/private/comment {4}\r\n").state==Wire::Literal);
 check(ParseWire("a SETMETADATA INBOX (/private/comment {0}\r\n").state==Wire::Literal);
 r=request("a SETMETADATA INBOX (/private/comment {0}\r\n)\r\n"); check(r.changes[0].value.empty() && !r.changes[0].remove);
 std::string binary("a\0\r\n\xff",5);
 r=request("a SETMETADATA INBOX (/private/comment ~{5}\r\n"+binary+")\r\n"); check(r.changes[0].value==binary);
 r=request("a SETMETADATA INBOX (/private/comment {4}\r\nx\r\ny)\r\n"); check(r.changes[0].value=="x\r\ny");
 for(auto s : {"a GETMETADATA (DEPTH 2) INBOX /private\r\n", "a GETMETADATA INBOX (/private/comment /PRIVATE/COMMENT)\r\n", "a SETMETADATA INBOX (/private/comment unquoted)\r\n", "a SETMETADATA INBOX (/private/comment)\r\n", "a GETMETADATA INBOX /private//comment\r\n", "a GETMETADATA INBOX /shared/\r\n", "a GETMETADATA (MAXSIZE 4294967296) INBOX /shared\r\n", "a SETMETADATA INBOX ()\r\n"}) {
  auto w=ParseWire(s); Request bad; check(w.state!=Wire::Complete || !ParseRequest(w.tokens,bad));
 }
 check(ParseWire("a SETMETADATA INBOX (/private/comment {65537}\r\n").state==Wire::TooLarge);
 check(ParseWire("a SETMETADATA INBOX (/private/comment {999999999999999999999}\r\n").state==Wire::Bad);
 check(ParseWire("a SETMETADATA INBOX (/private/comment {1+}\r\n").state==Wire::Bad);
 check(Matches("/private/a/b","/private",-1)); check(!Matches("/private/a/b","/private",1));
 check(Matches("/private/a","/private",1)); check(!Matches("/private/abc","/private/a",-1));
 check(Unhex(Hex(binary))==binary); check(Value(binary)=="~{5}\r\n"+binary);
 bool threw=false; try { Unhex("xx"); } catch(...) { threw=true; } check(threw);
 std::string all; for(int i=0;i<256;++i) all+=char(i); check(Unhex(Hex(all))==all);
 check(ParseWire("a GETMETADATA INBOX \"/private/comment\"\r\nb NOOP\r\n").state==Wire::Bad);
 check(LogPreview(binary)=="<binary 5 bytes>");
 check(LogPreview("line\r\nnext").find("\\r\\n")!=std::string::npos);
 check(LogPreview(std::string(10000,'x')).size()<320);
 check(LogPreview(std::string("\xc0\xaf",2))=="<binary 2 bytes>");
 check(LogPreview(std::string("\xed\xa0\x80",3))=="<binary 3 bytes>");
 check(LogPreview(std::string("\xc3\xbc",2)).find("binary")==std::string::npos);
 check(LogPreview(std::string(255,'a')+"\xc3\xbc").find("\xc3")==std::string::npos);
 std::cout << checks << " METADATA protocol checks passed.\n";
}
