#include <annotation.hpp>
#include <cassert>
#include <string>
int main() {
 cova::Snapshot a;
 std::size_t id=a.sources->add("class A { int value; };\n");
 a.types.emplace_back();
 a.types.back().name="A";
 a.types.back().qualified="A";
 a.types.back().sourceSpan=cova::SourceSpan(id,0,23);
 a.types.back().fields.emplace_back();
 a.types.back().fields.back().sourceSpan=cova::SourceSpan(id,10,20);
 a.linkTypes();
 assert(a.types[0].spelling().str().find("class A") == 0);
 cova::Snapshot b=a;
 assert(b.types[0].spelling().str().find("class A") == 0);
 cova::Snapshot c(std::move(b));
 assert(c.types[0].spelling().str().find("class A") == 0);
 a = c;
 assert(a.types[0].spelling().str().find("class A") == 0);
 return 0;
}
