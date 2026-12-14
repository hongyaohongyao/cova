#include "project.hpp"
#include <tree_sitter/api.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>

extern "C" const TSLanguage* tree_sitter_cova();

namespace covac {
namespace {
using Node = TSNode;
using View = std::string_view;
using Symbol = TSSymbol;

struct Tree {
    const string& source;
    const string& file;
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser{ts_parser_new(), ts_parser_delete};
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree{nullptr, ts_tree_delete};

    Tree(const string& text, const string& path) : source(text), file(path) {
        if (source.size() > UINT32_MAX || !ts_parser_set_language(parser.get(), tree_sitter_cova()))
            error(file, "unsupported file size or parser ABI");
        tree.reset(ts_parser_parse_string(parser.get(), nullptr, source.data(), uint32_t(source.size())));
        if (!tree) error(file, "Tree-sitter parsing failed");
    }
    Node root() const { return ts_tree_root_node(tree.get()); }
    View text(Node n) const {
        if (ts_node_is_null(n)) return {};
        return View(source).substr(ts_node_start_byte(n), ts_node_end_byte(n)-ts_node_start_byte(n));
    }
    string where(Node n) const {
        const auto p = ts_node_start_point(n);
        return file + ":" + std::to_string(p.row+1) + ":" + std::to_string(p.column+1);
    }
};
Node field(Node n, View name) {
    return ts_node_child_by_field_name(n, name.data(), uint32_t(name.size()));
}
Symbol symbol(View name) {
    return ts_language_symbol_for_name(tree_sitter_cova(), name.data(), uint32_t(name.size()), true);
}
struct Subject {
    Node node;
    vector<Node> attributes;
};
struct Edit {
    uint32_t begin, end;
    string replacement;
};

// The CST owns every extent. No source line scanning or keyword tokenizer.
class Context {
public:
    Tree syntax;
    vector<Subject> subjects;
    std::map<string, vector<Node>> tags;
    vector<Edit> edits;
    explicit Context(const string& s, const string& file) : syntax(s,file) {}
    void replace(Node n, string text) {
        // Preserve byte offsets and line numbers for SDK source ranges.
        auto original = syntax.text(n);
        if (text.size()>original.size()) error(syntax.where(n),"annotation expansion exceeds source span");
        for (size_t i=text.size();i<original.size();++i)
            text += original[i]=='\n' ? '\n' : ' ';
        edits.push_back({ts_node_start_byte(n), ts_node_end_byte(n), std::move(text)});
    }
    string apply() {
        std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b){return a.begin < b.begin;});
        string out;
        size_t previous=0;
        for (const auto& edit : edits) {
            if (edit.begin < previous) error(syntax.file, "overlapping processor edits");
            out.append(syntax.source, previous, edit.begin-previous);
            out += edit.replacement;
            previous=edit.end;
        }
        return out.append(syntax.source,previous);
    }
    string name(Node n) const { auto key=syntax.text(field(n,"name")).substr(1); return string(key.starts_with("::")?key.substr(2):key); }
    void collect(Node n) {
        if (ts_node_is_error(n) || ts_node_is_missing(n))
            error(syntax.where(n), "invalid Cova syntax near " + string(syntax.text(n).substr(0,48)));
        const auto handler = collectors.find(ts_node_symbol(n));
        if (handler != collectors.end()) handler->second(*this,n);
        for (uint32_t i=0;i<ts_node_child_count(n);++i) collect(ts_node_child(n,i));
    }
    using Handler = void(*)(Context&,Node);
    static void subject(Context& c, Node n) { c.subjects.push_back({n,{}}); }
    static void declaration(Context& c, Node n) {
        auto cursor = ts_node_child_count(n);
        unsigned names = 0;
        for (uint32_t i=0;i<cursor;++i) {
            auto key = ts_node_field_name_for_child(n,i);
            names += key && View(key)=="declarator";
        }
        if (names>1) error(c.syntax.where(n),"declare one entity per declaration");
        subject(c,n);
    }
    static void reject(Context& c, Node n) {
        error(c.syntax.where(n),"native preprocessor input is not Cova syntax");
    }
    static void annotation(Context& c,Node n) { c.tags[c.name(n)].push_back(n); }
    inline static const std::map<Symbol,Handler> collectors{
        {symbol("annotation"),annotation}, {symbol("declaration"),declaration},
        {symbol("field_declaration"),declaration}, {symbol("function_definition"),subject},
        {symbol("class_specifier"),subject}, {symbol("struct_specifier"),subject},
        {symbol("enum_specifier"),subject}, {symbol("template_declaration"),subject},
        {symbol("alias_declaration"),subject}, {symbol("type_definition"),subject},
        {symbol("compound_statement"),subject}, {symbol("annotation_block"),subject},
        {symbol("preproc_def"),reject}, {symbol("preproc_function_def"),reject},
        {symbol("preproc_if"),reject}, {symbol("preproc_ifdef"),reject},
        {symbol("preproc_call"),reject}, {symbol("preproc_include"),reject}
    };
};

struct IncludeProcessor {
    void process(Context& c) const {
        for (auto n:c.tags["include"]) {
            auto args=field(n,"arguments");
            if (ts_node_is_null(args) || ts_node_named_child_count(args)!=1)
                error(c.syntax.where(n),"expected #include(\"path\")");
            auto literal=ts_node_named_child(args,0);
            auto path=c.syntax.text(literal);
            if (ts_node_symbol(literal)!=symbol("string_literal") || path.size()<3 ||
                path.front()!='"' || path.back()!='"' ||
                path.substr(1,path.size()-2).find_first_of("\r\n\"<>\\")!=View::npos)
                error(c.syntax.where(n),"expected a nonempty literal include path using /");
            c.replace(n,"#include <"+string(path.substr(1,path.size()-2))+">");
        }
    }
};
struct DirectiveProcessor {
    void process(Context& c) const {
        for (auto key:{"define","undef","pragma","error","warning","line"})
            for (auto n:c.tags[key]) error(c.syntax.where(n),"unsupported directive #"+string(key));
        for (auto key:{"if","ifdef","ifndef","elif","else","endif"}) {
            for (auto n:c.tags[key]) {
                auto args=field(n,"arguments");
                const bool empty=View(key)=="else" || View(key)=="endif";
                if (ts_node_is_null(args) || ts_node_named_child_count(args) != (empty ? 0u : 1u))
                    error(c.syntax.where(n),"wrong arguments for #"+string(key));
                auto value=c.syntax.text(args);
                if (!empty) {
                    value.remove_prefix(1);
                    value.remove_suffix(1);
                    if (value.empty() || value.find_first_of("\r\n")!=View::npos)
                        error(c.syntax.where(n),"expected a single line condition");
                }
                c.replace(n,"#"+string(key)+(empty?"":" "+string(value)));
            }
        }
    }
};
} // namespace

static Attribute metadata(const Tree& tree, Node tag, const string& name) {
    Attribute result{name,{},tree.where(tag)};
    auto args=field(tag,"arguments");
    if (ts_node_is_null(args)) return result;
    std::set<string> keys;
    for (uint32_t i=0;i<ts_node_named_child_count(args);++i) {
        auto value=ts_node_named_child(args,i);
        if (ts_node_is_extra(value)) continue;
        if (!result.args.empty()) result.args+=", ";
        auto left=field(value,"left");
        auto right=field(value,"right");
        if (ts_node_symbol(value)==symbol("assignment_expression") &&
            !ts_node_is_null(left) && !ts_node_is_null(right)) {
            auto key=string(tree.text(left));
            if (ts_node_symbol(left)!=symbol("identifier") || !keys.insert(key).second)
                error(tree.where(left),"invalid or duplicate annotation key");
            result.args+="::cova::detail::ArgumentKey{\""+key+"\"} = ";
            value=right;
        }
        result.args+=tree.text(value);
    }
    return result;
}

void parse_source(Project& p, size_t unit, const string& source,const string& file,Input input, string ns, const string& owner) {
    // Parse generated members in class context, including access labels and constructors.
    const string prefix = owner.empty() ? "" : "struct CovaGenerated {\n";
    const string wrapped = owner.empty() ? "" : prefix + source + "\n};";
    Context c(owner.empty() ? source : wrapped,file);
    c.collect(c.syntax.root());
    IncludeProcessor{}.process(c);
    DirectiveProcessor{}.process(c);
    // Bind metadata to the actual subject, never to the next unrelated declaration.
    const std::set<string> directives{"include","if","ifdef","ifndef","elif","else","endif"};
    std::map<uint32_t,size_t> by_start;
    for (size_t i=0;i<c.subjects.size();++i)
        by_start.emplace(ts_node_start_byte(c.subjects[i].node),i);
    for (auto& [name, annotations]:c.tags) {
        if (directives.count(name)) continue;
        for (auto tag:annotations) {
            auto next=ts_node_next_named_sibling(tag);
            while (!ts_node_is_null(next) && (ts_node_is_extra(next) ||
                   ts_node_symbol(next)==symbol("annotation"))) next=ts_node_next_named_sibling(next);
            auto target=name=="private_scope"?ts_node_parent(tag):next;
            if (ts_node_is_null(target) || !by_start.contains(ts_node_start_byte(target)))
                error(c.syntax.where(tag),"annotation needs a subject");
            c.subjects.at(by_start.at(ts_node_start_byte(target))).attributes.push_back(tag);
            c.replace(tag, name=="private_scope" ? "@private_scope" : "");
        }
    }
    const auto start=p.decls.size(), buffer=p.sources.size();
    parse(p,unit,c.apply().substr(prefix.size(),source.size()),file,input,ns,owner);
    p.sources.at(buffer)=source;
    std::map<size_t,Decl*> lowered;
    auto index=[&](auto&& self,Decl& d)->void {
        if (!d.file.empty()) lowered.emplace(d.source_begin,&d);
        for(auto& m:d.members) self(self,m);
    };
    for(size_t i=start;i<p.decls.size();++i) index(index,p.decls[i]);
    for(auto& subject:c.subjects) {
        std::sort(subject.attributes.begin(),subject.attributes.end(),[](Node a,Node b){
            return ts_node_start_byte(a)<ts_node_start_byte(b);
        });
        for(auto tag:subject.attributes) {
            auto name=c.name(tag);
            if(name=="private_scope") continue;
            auto pos=lowered.find(ts_node_start_byte(subject.node));
            if (input==Input::generated) error(c.syntax.where(tag),"processors may not introduce new annotations");
            if (input!=Input::business || pos==lowered.end())
                error(c.syntax.where(tag),"unsupported annotation target");
            auto& d=*pos->second;
            d.source_begin=std::min(d.source_begin,size_t(ts_node_start_byte(tag)));
            d.attrs.push_back(metadata(c.syntax,tag,name));
        }
    }
}
} // namespace covac
