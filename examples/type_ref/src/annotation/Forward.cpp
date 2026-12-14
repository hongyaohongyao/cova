#include <annotation.hpp>
#include <string>

struct ForwardProcessor : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& field : ctx.fields("Forward")) {
            const auto* type = field.type.declaration;
            if (!type || field.isStatic || field.type.isPartial || field.type.isArray ||
                field.type.isPointer() || field.type.isReference() || field.type.isVolatile)
                ctx.error(field.origin + " #Forward needs a single non-volatile Cova instance held by value");

            for (const auto& method : type->methods) {
                if (!method.has("Expose")) continue;
                if (method.access != "public" || method.isStatic || method.isConstructor ||
                    method.isDestructor || method.isDeleted || method.isPureVirtual || method.isDefaulted)
                    ctx.error(method.origin + " #Expose needs a callable public instance method");
                if (method.isVolatile || method.isRValueQualified || method.isConsteval ||
                    method.returnType.isPartial || method.name.compare(0, 8, "operator") == 0)
                    ctx.error(method.origin + " unsupported signature for #Expose: " + method.signature);
                if (!method.noexceptExpression.empty())
                    ctx.error(method.origin + " #Expose cannot move conditional noexcept to a new scope");
                if (field.type.isConst && !method.isConst)
                    ctx.error(method.origin + " cannot call a non-const method on " + field.name);

                std::string params;
                std::string args;
                for (const auto& p : method.parameters) {
                    if (p.name.empty()) ctx.error(method.origin + " needs named parameters");
                    if (p.type.isPartial)
                        ctx.error(method.origin + " cannot rebuild parameter " + p.name + " from a partial type");
                    if (!args.empty()) {
                        params += ", ";
                        args += ", ";
                    }
                    if (p.type.isArray) {
                        // Place the name before the array bounds, as in "const int xy[2]".
                        const auto bracket = p.type.spelling.find('[');
                        if (bracket == std::string::npos || p.type.spelling.find_first_of("(<") < bracket)
                            ctx.error(method.origin + " #Expose only supports simple array element types");
                        params += p.type.spelling.substr(0, bracket) + " " + p.name;
                        for (const auto& dim : p.type.arrayDimensions) params += "[" + dim + "]";
                    } else {
                        params += p.type.spelling + " " + p.name;
                    }
                    if (!p.defaultValue.empty()) params += " = " + p.defaultValue;
                    // A named rvalue reference is an lvalue in the wrapper body.
                    args += p.type.isRValueReference
                        ? "static_cast<" + p.type.spelling + ">(" + p.name + ")"
                        : p.name;
                }
                std::string suffix;
                if (method.isConst) suffix += " const";
                if (method.isLValueQualified) suffix += " &";
                if (method.isNoexcept) suffix += " noexcept";
                ctx.addMember(field.owner,
                    "public: " + method.returnType.spelling + " " + method.name + "(" + params +
                    ")" + suffix + " { return this->" + field.name +
                    "." + method.name + "(" + args + "); }");
            }
        }
    }
};

COVA_PROCESSOR(ForwardProcessor)
