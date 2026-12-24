// Windows Demo only. Translate source literals before React and TypeScript
// lowering. Text entered by the user and strings loaded from a board never
// pass through this visitor.
const english = require('./english.json');

function translate(value) {
  return Object.prototype.hasOwnProperty.call(english, value) ? english[value] : value;
}

function literal({node}) {
  const text = translate(node.value);
  if (text !== node.value) {
    node.value = text;
    delete node.extra;
  }
}

module.exports = function windowsDemoEnglish() {
  return {
    name:'windows-demo-english',
    visitor: {
      Program(program, state) {
        const file = (state.filename ?? '').replace(/\\/g, '/');
        if (!/(?:^|\/)(?:@mostorm\/axiom-react-native|vendor\/common)\/(?:example\.tsx|src\/|api\/demo-)/.test(file)) return;
        program.traverse({
          StringLiteral: literal,
          JSXText: literal,
          TemplateLiteral({node}) {
            // The marker preserves substitutions, including user-provided names.
            const original = node.quasis.map(part => part.value.cooked).join('§');
            const text = translate(original);
            if (text === original) return;
            const fields = text.split('§');
            if (fields.length !== node.quasis.length) throw Error('Invalid Demo translation');
            fields.forEach((field, index) => {
              node.quasis[index].value = {raw:field, cooked:field};
            });
          },
        });
      },
    },
  };
};
