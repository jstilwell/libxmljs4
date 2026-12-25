const { expectClean, run } = require('./child');
const libxml = require('../index');

const list = (n, item) => Array.from({ length: n }, (_, i) => item(i)).join('');
const dtd = (body, root = '<r/>') => `<!DOCTYPE r [${body}]>${root}`;

// Parsing these took quadratic time: with the sizes used here, from 8 seconds
// to several minutes each. It now takes well under a second.
describe('large inputs parse in linear time', () => {
  it.each([
    ['attributes', `'<r ' + list(80000, (i) => 'a' + i + '="" ') + '/>'`],
    [
      'prefixed attributes',
      `'<r xmlns:p="u" ' + list(80000, (i) => 'p:a' + i + '="" ') + '/>'`,
    ],
    [
      'namespace declarations',
      `'<r ' + list(60000, (i) => 'xmlns:n' + i + '="u" ') +
        list(60000, (i) => 'n' + i + ':a="" ') + '/>'`,
    ],
    [
      'elements below many namespace declarations',
      `'<r ' + list(100000, (i) => 'xmlns:n' + i + '="u" ') + '>' +
        '<n0:c/><c/>'.repeat(100000) + '</r>'`,
    ],
    [
      'ID attribute declarations',
      `'<!DOCTYPE r [<!ATTLIST a ' + list(12000, (i) => 'a' + i + ' ID #IMPLIED ') +
        '>]><r/>'`,
    ],
    [
      'enumerated values',
      `'<!DOCTYPE r [<!ATTLIST a b (' + list(90000, (i) => 'x' + i + '|') +
        'z) #IMPLIED>]><r/>'`,
    ],
    [
      'enumerated notations',
      `'<!DOCTYPE r [<!ATTLIST a b NOTATION (' +
        list(90000, (i) => 'x' + i + '|') + 'z) #IMPLIED>]><r/>'`,
    ],
    [
      'attributes with sax1',
      `'<r ' + list(160000, (i) => 'a' + i + '="" ') + '/>'`,
      '{ sax1: true }',
    ],
    [
      'attributes and default attributes with sax1',
      `'<!DOCTYPE r [<!ATTLIST r ' + list(80000, (i) => 'a_' + i + ' CDATA "" ') +
        '>]><r ' + list(80000, (i) => 'a' + i + '="" ') + '/>'`,
      '{ sax1: true, dtdattr: true }',
    ],
  ])('%s', (_name, source, options = '{}') => {
    const res = run(
      `
      const list = (n, item) =>
        Array.from({ length: n }, (_, i) => item(i)).join('');
      out(libxml.parseXml(${source}, ${options}).root().name());
    `,
      { timeout: 6000 }
    );
    expectClean(res);
    expect(res.values).toEqual(['r']);
  });

  it('HTML attributes', () => {
    const res = run(
      `
      const source = '<p ' +
        Array.from({ length: 80000 }, (_, i) => 'a' + i + '="" ').join('') +
        'a7="again">';
      const doc = libxml.parseHtml(source);
      out(doc.get('//p').attrs().length);
      out(doc.errors.map((e) => e.message.trim()));
    `,
      { timeout: 6000 }
    );
    expectClean(res);
    expect(res.values).toEqual([80000, ['Attribute a7 redefined']]);
  });

  it('default attributes are limited', () => {
    const res = run(
      `
      const list = (n, item) =>
        Array.from({ length: n }, (_, i) => item(i)).join('');
      const source = '<!DOCTYPE r [<!ATTLIST a ' +
        list(6000, (i) => 'b' + i + ' CDATA "" ') + '>]><r>' +
        '<a/>'.repeat(50000) + '</r>';
      for (const options of [
        {}, { dtdattr: true }, { dtdattr: true, sax1: true },
      ]) {
        try {
          out(libxml.parseXml(source, options).root().name());
        } catch (e) {
          out(e.message.trim());
        }
      }
      try {
        new libxml.SaxParser().parseString(source);
      } catch (e) {
        out(e.message);
      }
    `,
      { timeout: 6000 }
    );
    expectClean(res);
    const message = 'Maximum entity amplification factor exceeded';
    expect(res.values).toHaveLength(4);
    for (const value of res.values) expect(value).toContain(message);
  });

  it('default attributes of ordinary documents are not limited', () => {
    // More than ten defaults per element, and a million in total.
    const res = run(`
      const names = Array.from({ length: 12 }, (_, i) => 'attr' + i);
      for (const sax1 of [false, true]) {
        const doc = libxml.parseXml(
          '<!DOCTYPE r [<!ATTLIST cell ' +
            names.map((n) => n + ' CDATA "- topic/cell "').join(' ') +
            '>]><r>' + '<cell attr3="own">x</cell>'.repeat(100000) + '</r>',
          { dtdattr: true, sax1 }
        );
        const cell = doc.root().child(99999);
        out([cell.attrs().length, cell.attr('attr3').value()]);
      }
    `);
    expectClean(res);
    expect(res.values).toEqual([
      [12, 'own'],
      [12, 'own'],
    ]);
  });
});

// Large start tags use a hash table, small ones a plain loop.
describe.each([
  ['small', 3],
  ['large', 200],
])('duplicate checks in a %s start tag', (_name, n) => {
  const fill = list(n, (i) => ` f${i}="" xmlns:g${i}="urn:${i}"`);
  const errors = (source, options) =>
    libxml
      .parseXml(source, { recover: true, ...options })
      .errors.map((e) => e.message.trim());

  it('reports each kind of duplicate', () => {
    expect(errors(`<r a="1"${fill} b="" a="2"/>`)).toEqual([
      'Attribute a redefined',
    ]);
    expect(
      errors(`<r xmlns:p="u" xmlns:q="u"${fill} p:a="" b="" q:a=""/>`)
    ).toEqual(["Namespaced Attribute a in 'u' redefined"]);
    expect(errors(`<r xmlns:p="u"${fill} p:a="" p:a=""/>`)).toEqual([
      'Attribute p:a redefined',
    ]);
    expect(errors(`<r xmlns:p="u"${fill} xmlns:p="v"/>`)).toEqual([
      'Attribute xmlns:p redefined',
    ]);
    expect(errors(`<r xmlns="urn:u"${fill} xmlns="urn:v"/>`)).toEqual([
      'Attribute xmlns redefined',
    ]);
    expect(errors(`<r xmlns:p="u"${fill} p:a="" a="" x:a=""/>`)).toEqual([
      'Namespace prefix x for a on r is not defined',
    ]);
  });

  it('keeps written attributes over defaults', () => {
    const source = dtd(
      `<!ATTLIST r ${list(n, (i) => `d${i} CDATA "default" `)}>`,
      `<r${fill} d1="written"/>`
    );
    const attrs = libxml
      .parseXml(source, { dtdattr: true })
      .root()
      .attrs()
      .map((a) => `${a.name()}=${a.value()}`);
    expect(attrs).toHaveLength(2 * n);
    expect(attrs.filter((a) => a.startsWith('d1='))).toEqual(['d1=written']);
    expect(attrs.at(-1)).toBe(`d${n - 1}=default`);
  });

  it('finds the nearest namespace declaration', () => {
    const doc = libxml.parseXml(
      `<r xmlns:p="outer" xmlns="d"${fill}>` +
        `<a xmlns:p="inner"${fill}><p:x p:k=""/></a><p:y/><b xmlns=""><c/></b>` +
        `<z ${fill}><g1:w/></z><p:y xmlns:p="again"/><y/></r>`
    );
    const names = doc
      .find('//*')
      .map((e) => `${e.name()}:${e.namespace()?.href()}`);
    expect(names).toEqual([
      'r:d',
      'a:d',
      'x:inner',
      'y:outer',
      'b:undefined',
      'c:undefined',
      'z:d',
      'w:urn:1',
      'y:again',
      'y:d',
    ]);
    expect(doc.get('//@*[local-name()="k"]').namespace().href()).toBe('inner');
  });

  it('reports repeated enumerated values', () => {
    const values = list(n, (i) => `v${i}|`);
    expect(
      errors(dtd(`<!ATTLIST r a (${values}v1|w) #IMPLIED>`)).join()
    ).toContain('token v1 duplicated');
    expect(errors(dtd(`<!ATTLIST r a (${values}w) #IMPLIED>`))).toEqual([]);
  });
});
