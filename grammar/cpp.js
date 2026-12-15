// Pure C++ compatibility layer over the unmodified upstream submodule.
// Remove each override once the pinned grammar passes the associated cases.
const CPP = require('../third_party/tree-sitter-cpp/grammar');

module.exports = grammar(CPP, {
  name: 'cpp',
  // Both template forms reduce the same head before parsing arguments.
  conflicts: ($, base) => {
    const isTemplate = rule =>
      rule.name === 'template_type' || rule.name === 'template_function';
    const heads = base.filter(group => group.some(isTemplate)).map(group => {
      const names = group.map(rule => isTemplate(rule) ? '_template_id' : rule.name);
      return [...new Set(names)].map(name => $[name]);
    });
    return base.concat([
      [$._enum_base_clause, $._template_id],
      [$.template_method, $._template_id],
      [$._class_name, $._template_id],
      [$.type_specifier, $._template_id],
    ], heads);
  },
  rules: {
    // Give the shared head an early bonus, then keep a net +1 for types
    // and zero for functions. Both name fields expose a single identifier.
    _template_id: $ => prec.dynamic(2, $.identifier),
    template_function: $ => prec.dynamic(-2, seq(
      field('name', $._template_id),
      field('arguments', $.template_argument_list),
    )),
    // Prefer nested type arguments over interpreting them as function names.
    template_type: $ => prec.dynamic(-1, seq(
      field('name', $._template_id),
      field('arguments', $.template_argument_list),
    )),
    // Functional conversion with a decltype-specifier.
    call_expression: ($, base) => choice(base, seq(
      field('function', $.decltype), field('arguments', $.argument_list),
    )),
    binary_expression: ($, base) => choice(base, prec.left(14, seq(
      field('left', $.expression), field('operator', '->*'), field('right', $.expression),
    ))),
    // tree-sitter-cpp#375 (11d27b9). The inherited body already includes try_statement.
    function_definition: ($, base) => ({
      ...base,
      members: base.members.map(e => e.name !== 'body' ? e : choice(
        e,
        prec.dynamic(1, $.default_method_clause),
        prec.dynamic(1, $.delete_method_clause),
      )),
    }),
    // Abstract member pointers in type aliases, including T Owner::*.
    abstract_pointer_declarator: ($, base) => choice(base, prec.right(seq(
      field('scope', choice($._namespace_identifier, $.template_type)),
      '::', '*', repeat($.type_qualifier),
      field('declarator', optional($._abstract_declarator)),
    ))),
    pointer_field_declarator: ($, base) => choice(
      base,
      prec.dynamic(1, prec.right(seq(
        field('scope', choice($._namespace_identifier, $.template_type)),
        '::', '*', repeat($.type_qualifier),
        field('declarator', $._field_declarator),
      ))),
    ),

    // tree-sitter-cpp#386 (2cfe4bc).
    optional_parameter_declaration: $ => seq(
      $._declaration_specifiers,
      field('declarator', optional(choice($._declarator, $._abstract_declarator))),
      '=',
      field('default_value', choice($.expression, $.initializer_list)),
    ),
    field_declaration: $ => {
      const initializer = seq('=', field('default_value', choice($.expression, $.initializer_list)));
      // Local addition: unnamed bit-fields, including zero-width alignment fields.
      const item = choice($.bitfield_clause, seq(field('declarator', $._field_declarator), optional(choice(
        seq($.bitfield_clause, optional(initializer)),
        field('default_value', $.initializer_list),
        initializer,
      ))));
      return seq($._declaration_specifiers, optional(seq(item, repeat(seq(',', item)))),
        optional($.attribute_specifier), ';');
    },
  },
});
