// Strip inherited directive alternatives. Only Cova annotations may start with #.
const CPP = require('tree-sitter-cpp/grammar');
function items(rule) {
  return rule.members.flatMap(item => {
    if (item.type === 'CHOICE') return items(item);
    const name = item.content?.name || item.name || '';
    return name.startsWith('preproc_') ? [] : [item];
  });
}
const scope = ($, base) => choice(...items(base), $.annotation, $.annotation_block);
module.exports = grammar(CPP, {
  name: 'cova',
  conflicts: ($, base) => base.concat([[$._declarator, $.deleted_function]]),
  rules: {
    _top_level_item: ($, base) => choice(scope($, base), $.deleted_function),
    deleted_function: $ => seq($._declaration_specifiers, field('declarator', $.function_declarator), '=', 'delete', ';'),
    _field_declarator: ($, base) => choice(base, $.member_pointer),
    member_pointer: $ => prec.right(seq($.identifier, '::', '*', field('declarator', $._field_declarator))),
    optional_parameter_declaration: $ => seq($._declaration_specifiers,
      optional(field('declarator', choice($._declarator, $._abstract_declarator))),
      '=', field('default_value', $.expression)),
    field_declaration: ($, base) => choice(base, seq($._declaration_specifiers, $.bitfield_clause, ';')),
    bitfield_clause: $ => seq(':', $.expression, optional(seq('=', $.expression))),
    _block_item: scope,
    _field_declaration_list_item: ($, base) => choice(...items(base), $.annotation),
    annotation_block: $ => prec(2, seq(field('annotation', $.annotation), field('body', $.declaration_list))),
    annotation: $ => prec.right(seq(
      field('name', $.annotation_name),
      optional(field('arguments', $.argument_list))
    )),
    annotation_name: $ => token(prec(10, /#(::)?[a-zA-Z_]\w*(::[a-zA-Z_]\w*)*/)),
  }
});
