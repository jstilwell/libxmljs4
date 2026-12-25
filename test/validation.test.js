const { expectClean, run } = require('./child');
const libxml = require('../index');

const XSD = 'xmlns:xs="http://www.w3.org/2001/XMLSchema"';
const RNG = 'xmlns="http://relaxng.org/ns/structure/1.0"';
const SCH = 'xmlns="http://purl.oclc.org/dsdl/schematron"';

describe('validate()', () => {
  it('leaves the schema document as it was', () => {
    const source =
      `<xs:schema ${XSD}>\n  <!-- note -->\n  ` +
      '<xs:element name="r" type="xs:int"/>\n</xs:schema>';
    const xsd = libxml.parseXml(source);
    const comment = xsd.root().child(1);

    for (let i = 0; i < 2; i++) {
      expect(libxml.parseXml('<r>1</r>').validate(xsd)).toBe(true);
      expect(libxml.parseXml('<r>x</r>').validate(xsd)).toBe(false);
    }
    expect(comment.text()).toBe(' note ');
    expect(comment.parent().name()).toBe('schema');
    expect(xsd.toString()).toBe(libxml.parseXml(source).toString());
  });

  it('can validate a schema document against itself', () => {
    const xsd = libxml.parseXml(
      `<xs:schema ${XSD}> <xs:element name="r"/> </xs:schema>`
    );
    expect(xsd.validate(xsd)).toBe(false);
    expect(xsd.root().childNodes()).toHaveLength(3);
  });
});

describe('schematronValidate()', () => {
  const rule = (context, test) =>
    `<rule context="${context}"><assert test="${test}">bad</assert></rule>`;

  it('checks patterns that have no id or name', () => {
    const schema = libxml.parseXml(
      `<schema ${SCH}><pattern id="p">${rule('r', 'true()')}</pattern>` +
        `<pattern>${rule('r', '@k')}</pattern></schema>`
    );
    const bad = libxml.parseXml('<r/>');
    expect(bad.schematronValidate(schema)).toBe(false);
    expect(bad.validationErrors).toHaveLength(1);
    expect(bad.validationErrors[0].message).toContain('bad');

    const good = libxml.parseXml('<r k="1"/>');
    expect(good.schematronValidate(schema)).toBe(true);
    expect(good.validationErrors).toHaveLength(0);
  });
});

describe('rngValidate()', () => {
  it('accepts every name of a nested name choice', () => {
    const rng = libxml.parseXml(
      `<element ${RNG}><choice><name>a</name>` +
        '<choice><name>b</name><name>c</name></choice>' +
        '<name>d</name></choice><empty/></element>'
    );
    const valid = (name) => libxml.parseXml(`<${name}/>`).rngValidate(rng);
    expect(['a', 'b', 'c', 'd', 'e'].map(valid)).toEqual([
      true,
      true,
      true,
      true,
      false,
    ]);
  });
});

// Each of these looped forever, some while using more and more memory.
describe('schemas that used to hang', () => {
  const start = `<grammar ${RNG}><start>`;
  it.each([
    [
      'RELAX NG: nested name choice',
      'rngValidate',
      `${start}<element><choice><anyName/><choice><anyName/></choice></choice>` +
        '<empty/></element></start></grammar>',
      '<a/>',
      true,
    ],
    [
      'RELAX NG: group with a single repeated child',
      'rngValidate',
      `<grammar ${RNG} ns="urn:l"><start><ref name="l"/></start>` +
        '<define name="l"><element name="l"><group><zeroOrMore><ref name="l"/>' +
        '</zeroOrMore></group><optional><attribute name="fail"/></optional>' +
        '</element></define></grammar>',
      '<l xmlns="urn:l"><l/></l>',
      true,
    ],
    [
      'RELAX NG: cycle that the start pattern does not reach',
      'rngValidate',
      `${start}<notAllowed/></start><define name="s"><interleave>` +
        '<ref name="p"/></interleave></define><define name="p" ' +
        'combine="choice"><ref name="p"/></define></grammar>',
      '<r/>',
      'Invalid RELAX NG schema',
    ],
    [
      'RELAX NG: name choice without names',
      'rngValidate',
      `${start}<ref name="s"/></start><define name="s"><attribute><choice>` +
        '<choice>x</choice><choice type="int">5</choice></choice></attribute>' +
        '</define></grammar>',
      '<r/>',
      'Invalid RELAX NG schema',
    ],
    [
      'XSD: substitution group member that is not derived from its head',
      'validate',
      `<xs:schema ${XSD}><xs:simpleType name="U"><xs:union ` +
        'memberTypes="xs:string xs:int"/></xs:simpleType>' +
        '<xs:element name="head" type="U"/>' +
        '<xs:element name="m" substitutionGroup="head" type="xs:int"/>' +
        '</xs:schema>',
      '<head>1</head>',
      true,
    ],
    [
      'RELAX NG: many empty excepts',
      'rngValidate',
      `<element ${RNG}><interleave><element name="a"><empty/></element>` +
        `<element><anyName>${'<except/>'.repeat(40)}</anyName><empty/>` +
        '</element></interleave></element>',
      '<r/>',
      'Invalid RELAX NG schema',
    ],
  ])('%s', (_name, method, schema, doc, expected) => {
    const res = run(
      `
      const schema = libxml.parseXml(${JSON.stringify(schema)});
      try {
        out(libxml.parseXml(${JSON.stringify(doc)}).${method}(schema));
      } catch (e) {
        out(e.message);
      }
    `,
      { timeout: 3000 }
    );
    expectClean(res);
    expect(res.values).toEqual([expected]);
  });
});

it('a content model that is too large to compile is reported', () => {
  // The size of its state table overflowed, so it was written out of bounds.
  const res = run(`
    const names = Array.from({ length: 47000 }, (_, i) => 'e' + i);
    const doc = libxml.parseXml(
      '<!DOCTYPE r [<!ELEMENT r (' + names.join(',') + ')>]><r/>',
      { dtdvalid: true, recover: true }
    );
    out(doc.errors[0].message.startsWith('Content model of r is not det'));
  `);
  expectClean(res);
  expect(res.values).toEqual([true]);
});
