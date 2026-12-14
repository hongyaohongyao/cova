// Strip inherited directive alternatives. Only Cova annotations may start with #.
const CPP = require('./cpp');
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
  rules: {
    _top_level_item: scope,
    _block_item: ($, base) => choice(...items(base), $.annotation,
      alias($.statement_annotation_block, $.annotation_block)),
    statement_annotation_block: $ => prec(2, seq(field('annotation', $.annotation), field('body', $.compound_statement))),
    member_annotation_block: $ => prec(2, seq(field('annotation', $.annotation), field('body', $.field_declaration_list))),
    _field_declaration_list_item: ($, base) => choice(...items(base), $.annotation, alias($.member_annotation_block, $.annotation_block)),
    annotation_block: $ => prec(2, seq(field('annotation', $.annotation), field('body', $.declaration_list))),
    annotation: $ => prec.right(seq(
      field('marker', $.annotation_marker),
      field('name', $.annotation_name),
      optional(field('arguments', $.argument_list))
    )),
    annotation_marker: _ => token(prec(10, /#(::)?/)),
    annotation_name: _ => token.immediate(prec(10, /[a-zA-Z_]\w*(::[a-zA-Z_]\w*)*/)),
  }
});
