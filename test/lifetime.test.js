const { run, expectClean } = require('./child');

// Memory-safety and lifetime regressions. Each case runs in its own child
// process, because before its fix it crashed, hung, or aborted Node.
describe('garbage collection', () => {
  it('ignores ancestors whose wrapper is already collected', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a><b/></a></r>');
      (async () => {
        (() => { doc.get('//a').name(); })();
        gc();
        // <a>'s wrapper is collected here but not yet finalized.
        let b = doc.get('//b');
        const a = b.parent();
        b = null;
        await collect();
        out(a.name());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual(['a']);
  });

  it('text(value) frees the content it replaces', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a/><b><c/></b></r>');
      const kept = doc.get('//c');
      const before = libxml.memoryUsage();
      for (let i = 0; i < 50; i++) doc.root().text('x'.repeat(100000));
      out(libxml.memoryUsage() - before < 1e6);
      out([kept.name(), kept.parent().name(), kept.type()]);
    `);
    expectClean(res);
    expect(res.values).toEqual([true, ['c', 'b', 'element']]);
  });

  it('replacing a detached node does not leak the replacement', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a/></r>');
      const other = libxml.parseXml('<o z="1"><q/></o>');
      (async () => {
        await collect();
        const before = libxml.nodeCount();
        for (let i = 0; i < 200; i++) {
          doc.root().clone().replace('text');
          doc.root().clone().replace(other.root());
        }
        await collect();
        out(libxml.nodeCount() - before);
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([0]);
  });

  it('a namespace wrapper does not keep a detached node alive', () => {
    const res = run(`
      const doc = libxml.parseXml('<r xmlns:p="urn:p"><p:a>t</p:a></r>');
      const a = doc.root().child(0);
      (async () => {
        await collect();
        const before = libxml.nodeCount();
        for (let i = 0; i < 200; i++) a.clone().namespace();
        await collect();
        out(libxml.nodeCount() - before);
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([0]);
  });

  it('a namespace keeps its values after its document is collected', () => {
    const res = run(`
      const ns = (() =>
        libxml.parseXml('<p:r xmlns:p="urn:p"/>').root().namespace())();
      (async () => {
        await collect();
        out([ns.prefix(), ns.href()]);
        const el = new libxml.Document().node('x');
        el.namespace(ns);
        out(el.toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([['p', 'urn:p'], '<p:x xmlns:p="urn:p"/>']);
  });

  it('a node inserted next to a detached node outlives it', () => {
    const res = run(`
      const doc = new libxml.Document();
      const b = new libxml.Element(doc, 'b');
      (() => { new libxml.Element(doc, 'a').addNextSibling(b); })();
      (async () => {
        await collect();
        out(b.prevSibling());
        out(b.toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([null, '<b/>']);
  });
});

describe('worker threads', () => {
  it('memory a worker used is not charged to the next thread', () => {
    const res = run(`
      const { Worker } = require('node:worker_threads');
      new Worker(
        'const x = require(' + JSON.stringify(entry) + ');' +
        'globalThis.d = x.parseXml("<r>" + "<a>t</a>".repeat(30000) + "</r>");',
        { eval: true }
      ).on('exit', (code) => {
        out(code);
        out(libxml.parseXml('<r/>').root().name());
      });
    `);
    expectClean(res);
    expect(res.values).toEqual([0, 'r']);
  });

  it.each([
    ['parseXml', `x.parseXml(src)`],
    ['find', `doc.find('//a').length`],
    ['errors', `x.parseXml(bad, { recover: true })`],
    ['SaxParser', `new x.SaxParser({ startElementNS() {} }).parseString(src)`],
  ])('terminate() during %s leaves the process running', (_name, work) => {
    // The termination can land between any two native calls, so try several
    // moments.
    const res = run(`
      const { Worker } = require('node:worker_threads');
      const stopAfter = (ms) => new Promise((resolve) => {
        const w = new Worker(
          'const { parentPort } = require("node:worker_threads");' +
          'const x = require(' + JSON.stringify(entry) + ');' +
          'const src = "<r>" + "<a b=\\'1\\'>t</a>".repeat(50000) + "</r>";' +
          'const bad = "<r>" + "&u;".repeat(9000) + "</r>";' +
          'const doc = x.parseXml(src);' +
          'parentPort.postMessage(0); for (;;) ' + ${JSON.stringify(work)},
          { eval: true }
        );
        w.once('message', () =>
          setTimeout(() => w.terminate().then(resolve), ms));
      });
      (async () => {
        for (let i = 0; i < 12; i++) await stopAfter(11 + i * 4);
        out('alive');
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual(['alive']);
  });
});

describe('moving nodes', () => {
  it('a child taken from a removed parent keeps its namespace', () => {
    const res = run(`
      const doc = libxml.parseXml(
        '<r><p:a xmlns:p="urn:p"><p:b p:k="v"/></p:a></r>');
      const b = (() => {
        const a = doc.root().child(0);
        const child = a.child(0);
        child.remove();
        a.remove();
        return child;
      })();
      (async () => {
        await collect();
        out([b.namespace().prefix(), b.namespace().href()]);
        doc.root().addChild(b);
        out(doc.root().toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      ['p', 'urn:p'],
      '<r><p:b xmlns:p="urn:p" p:k="v"/></r>',
    ]);
  });

  it('declares a namespace only where it is not in scope', () => {
    const res = run(`
      const move = (xml) => {
        const doc = libxml.parseXml(xml);
        doc.root().child(1).addChild(doc.root().child(0));
        return doc.root().toString();
      };
      out(move('<r xmlns="urn:d" xmlns:p="urn:p"><p:a><b/></p:a><c/></r>'));
      out(move('<r><p:a xmlns:p="urn:p"><p:b/></p:a><c/></r>'));
      out(move('<r xmlns:p="urn:1"><p:a/><c xmlns:p="urn:2"/></r>'));
      out(move('<r xmlns:p="urn:1"><a p:k="v"/><c xmlns:p="urn:2"/></r>'));
      const doc = libxml.parseXml('<r><q xmlns:p="urn:p"><p:a><p:b/></p:a></q></r>');
      doc.root().addChild(doc.root().child(0).child(0));
      out(doc.root().toString());
    `);
    expectClean(res);
    expect(res.values).toEqual([
      '<r xmlns="urn:d" xmlns:p="urn:p"><c><p:a><b/></p:a></c></r>',
      '<r><c><p:a xmlns:p="urn:p"><p:b/></p:a></c></r>',
      '<r xmlns:p="urn:1"><c xmlns:p="urn:2"><p:a xmlns:p="urn:1"/></c></r>',
      '<r xmlns:p="urn:1"><c xmlns:p="urn:2"><a xmlns:p="urn:1" p:k="v"/></c></r>',
      '<r><q xmlns:p="urn:p"/><p:a xmlns:p="urn:p"><p:b/></p:a></r>',
    ]);
  });

  it('text(value) and replace() detach namespaces too', () => {
    const res = run(`
      const doc = libxml.parseXml(
        '<r><p:a xmlns:p="urn:p"><p:b/></p:a><p:c xmlns:p="urn:p"><p:d/></p:c></r>');
      const b = doc.root().child(0).child(0);
      const d = doc.root().child(1).child(0);
      (() => {
        doc.root().child(0).text('t');
        doc.root().child(1).child(0).replace('u');
        doc.root().text('gone');
      })();
      (async () => {
        await collect();
        out([b, d].map((n) => n.namespace().href()));
        doc.root().addChild(b).addChild(d);
        out(doc.root().toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      ['urn:p', 'urn:p'],
      '<r>gone<p:b xmlns:p="urn:p"/><p:d xmlns:p="urn:p"/></r>',
    ]);
  });

  it('a namespace from another document or branch is copied', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a xmlns:q="urn:q"/><b/></r>');
      (() => {
        const ns = libxml.parseXml('<p:x xmlns:p="urn:p"/>').root().namespace();
        doc.root().namespace(ns);
        const q = doc.root().child(0).namespaces(true)[0];
        doc.root().child(1).namespace(q);
        doc.root().child(0).remove();
      })();
      (async () => {
        await collect();
        out(doc.root().toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      '<p:r xmlns:p="urn:p"><q:b xmlns:q="urn:q"/></p:r>',
    ]);
  });

  it('XInclude end markers survive their start marker', () => {
    const res = run(`
      const fs = require('node:fs'), os = require('node:os'), path = require('node:path');
      const { pathToFileURL } = require('node:url');
      const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'lxjs-'));
      fs.writeFileSync(path.join(dir, 'i.xml'), '<i/>');
      const doc = libxml.parseXml(
        '<r><xi:include xmlns:xi="http://www.w3.org/2001/XInclude" href="i.xml"/></r>',
        { xinclude: true, baseUrl: pathToFileURL(path.join(dir, 'r.xml')).href });
      fs.rmSync(dir, { recursive: true });
      (() => { doc.root().child(0).remove(); })();
      (async () => {
        await collect();
        const end = doc.root().childNodes().at(-1);
        out([end.type(), end.namespace().href()]);
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      ['xinclude_end', 'http://www.w3.org/2001/XInclude'],
    ]);
  });

  it('root() copies a node that belongs to another document', () => {
    const res = run(`
      const target = new libxml.Document();
      const copy = (() => {
        const src = libxml.parseXml('<p:r xmlns:p="urn:p"><p:a k="v">t</p:a></p:r>');
        const node = src.root().child(0);
        const inserted = target.root(node);
        out(inserted === node);
        out(node.parent()?.name?.());
        return inserted;
      })();
      (async () => {
        await collect();
        out(copy.doc() === target);
        out(target.root() === copy);
        out(copy.attr('k').value());
        out(target.root().toString());
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      false,
      'r',
      true,
      true,
      'v',
      '<p:a xmlns:p="urn:p" k="v">t</p:a>',
    ]);
  });

  it('root() moves a node out of its own tree', () => {
    const res = run(`
      const doc = new libxml.Document();
      const outer = new libxml.Element(doc, 'outer');
      const inner = outer.node('inner');
      out(doc.root(inner) === inner);
      out([outer.toString(), doc.root().toString()]);
      const texts = new libxml.Document();
      texts.root(new libxml.Text(texts, 'a'));
      out(throws(() => texts.root(new libxml.Text(texts, 'b'))));
    `);
    expectClean(res);
    expect(res.values).toEqual([true, ['<outer/>', '<inner/>'], 'Error']);
  });

  it('refuses to put a node inside itself', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a><b><c/></b></a></r>');
      const a = doc.get('//a'), b = doc.get('//b'), c = doc.get('//c');
      out(throws(() => c.addChild(a)));
      out(throws(() => b.addChild(b)));
      out(throws(() => c.addNextSibling(a)));
      out(throws(() => c.addPrevSibling(b)));
      out(throws(() => c.replace(a)));
      out(doc.root().toString());
      const d = new libxml.Document();
      const x = new libxml.Element(d, 'x'), y = new libxml.Element(d, 'y');
      x.addNextSibling(y);
      y.addChild(x);
      out(y.toString());
      const e = libxml.parseXml('<!DOCTYPE r [<!ENTITY e "<b/>">]><r>&e;</r>');
      const ref = e.root().child(0);
      out(throws(() => ref.child(0).child(0).addChild(ref)));
    `);
    expectClean(res);
    expect(res.values).toEqual([
      'Error',
      'Error',
      'Error',
      'Error',
      'Error',
      '<r><a><b><c/></b></a></r>',
      '<y><x/></y>',
      'Error',
    ]);
  });

  it('inserting a node next to itself, or replacing it with itself, is a no-op', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a/>t</r>');
      const [a, t] = doc.root().childNodes();
      for (const n of [a, t]) {
        out(n.addNextSibling(n) === n);
        out(n.addPrevSibling(n) === n);
        out(n.replace(n) === n);
      }
      out(doc.root().toString());
    `);
    expectClean(res);
    expect(res.values).toEqual([...Array(6).fill(true), '<r><a/>t</r>']);
  });

  it('sibling inserts return the copy when the node is foreign', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a/>t</r>');
      const other = libxml.parseXml('<o/>');
      const [a, t] = doc.root().childNodes();
      const results = [
        a.addPrevSibling(other.root()),
        a.addNextSibling(other.root()),
        t.addPrevSibling(other.root()),
        t.addNextSibling(other.root()),
        t.replace(other.root()),
      ];
      out(results.map((n) => n.doc() === doc && n.parent() === doc.root()));
      out(doc.root().toString());
      out(other.toString({ declaration: false }).trim());
    `);
    expectClean(res);
    expect(res.values).toEqual([
      [true, true, true, true, true],
      '<r><o/><a/><o/><o/><o/><o/></r>',
      '<o/>',
    ]);
  });
});

describe('very deep trees', () => {
  it('can be cloned, copied, and collected', () => {
    const res = run(`
      const doc = new libxml.Document();
      const root = doc.node('a');
      let el = root;
      for (let i = 0; i < 100000; i++) el = el.node('a');
      el.text('end');
      const copies = [
        root.clone(),
        new libxml.Document().root(root),
        new libxml.Document().node('r').addChild(root).child(0),
      ];
      for (const copy of copies) out(copy.text());
      out(copies[0].toString() === root.toString());
      el = null;
      copies.length = 0;
      (async () => { await collect(); out('alive'); })();
    `);
    expectClean(res);
    expect(res.values).toEqual(['end', 'end', 'end', true, 'alive']);
  });
});

describe('nodes that are gone', () => {
  it('methods throw instead of crashing', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a k="1"/><b k="2"/></r>');
      const [a, b] = doc.root().childNodes();
      const old = a.attr('k');
      a.addChild(b.attr('k'));
      out(a.toString());
      for (const m of ['name', 'value', 'remove', 'parent', 'toString', 'node'])
        out(throws(() => old[m]()));
      out(throws(() => b.addChild(old)));
      for (const C of ['Element', 'Text', 'Comment', 'ProcessingInstruction'])
        out(throws(() => Reflect.construct(Object.getPrototypeOf(
          C === 'Element' ? a : new libxml[C](doc, 'x', 'y')
        ).constructor, []).type()));
    `);
    expectClean(res);
    expect(res.values).toEqual([
      '<a k="2"/>',
      ...Array(6).fill('Error'),
      'TypeError',
      ...Array(4).fill('Error'),
    ]);
  });

  it('setDtd() keeps the DTD it replaces alive', () => {
    const res = run(`
      const doc = libxml.parseXml(
        '<!DOCTYPE r [<!ENTITY e "<b>x</b>">]><r>&e;</r>');
      const dtd = doc.root().prevSibling();
      const ref = doc.root().child(0);
      doc.setDtd('q');
      doc.setDtd('s');
      out(dtd.type());
      out(ref.childNodes().length);
      out(ref.childNodes()[0].type());
      out(doc.getDtd().name);
      (async () => { await collect(); out('alive'); })();
    `);
    expectClean(res);
    expect(res.values).toEqual(['dtd', 1, 'entity_decl', 's', 'alive']);
  });

  it('changing or removing an ID attribute updates id()', () => {
    const res = run(`
      const doc = libxml.parseXml('<r><a xml:id="x"/><b xml:id="z"/></r>');
      (() => {
        const id = doc.get('//a').attr('id');
        id.value('y');
        out(['x', 'y'].map((v) => doc.find('id("' + v + '")').length));
        id.remove();
      })();
      (async () => {
        await collect();
        out(['x', 'y', 'z'].map((v) => doc.find('id("' + v + '")').length));
      })();
    `);
    expectClean(res);
    expect(res.values).toEqual([
      [0, 1],
      [0, 0, 1],
    ]);
  });

  it('objects that only look like ours are rejected', () => {
    const res = run(`
      const doc = libxml.parseXml('<r/>');
      const fakeDoc = Object.create(libxml.Document.prototype);
      out(throws(() => doc.validate(fakeDoc)));
      out(throws(() => doc.rngValidate(fakeDoc)));
      out(throws(() => doc.schematronValidate(fakeDoc)));
      out(throws(() => new libxml.Element(fakeDoc, 'a')));
      out(throws(() => new libxml.Text(fakeDoc, 'a')));
      out(throws(() => doc.root().addChild(Object.create(doc.root()))));
      out(throws(() => doc.root().addChild({ ...new libxml.Text(doc, 'a') })));
      const ns = doc.root().defineNamespace('p', 'urn:p');
      out(throws(() => doc.root().namespace(
        Object.setPrototypeOf(new libxml.Text(doc, 'a'), Object.getPrototypeOf(ns)))));
    `);
    expectClean(res);
    expect(res.values).toEqual(Array(8).fill(expect.stringMatching(/Error$/)));
  });

  it('exceptions from option getters reach the caller', () => {
    const res = run(`
      const boom = (name) => ({ get [name]() { throw new RangeError('boom'); } });
      const doc = libxml.parseXml('<r/>');
      const xsd = libxml.parseXml(
        '<xs:schema xmlns:xs="http://www.w3.org/2001/XMLSchema"><xs:element name="r"/></xs:schema>');
      for (const name of ['baseUrl', 'encoding', 'recover', 'huge', 'maxErrors']) {
        out(throws(() => libxml.parseXml('<r/>', boom(name))));
        out(throws(() => libxml.parseHtml('<p>', boom(name))));
      }
      out(throws(() => libxml.parseHtml('<p>', boom('excludeImpliedElements'))));
      out(throws(() => doc.find('/r', boom('p'))));
      out(throws(() => doc.validate(xsd, boom('maxErrors'))));
      for (const name of ['type', 'format', 'encoding', 'declaration']) {
        out(throws(() => doc.toString(boom(name))));
        out(throws(() => doc.root().toString(boom(name))));
      }
    `);
    expectClean(res);
    // Node#toString does not read \`encoding\`.
    expect(res.values).toEqual([
      ...Array(18).fill('RangeError'),
      null,
      'RangeError',
      'RangeError',
    ]);
  });

  it('sources of 2 GiB or more are rejected', () => {
    const res = run(`
      const big = Buffer.alloc(2 ** 31);
      out(throws(() => libxml.parseXml(big)));
      out(throws(() => libxml.parseHtml(big)));
    `);
    expectClean(res);
    expect(res.values).toEqual(['RangeError', 'RangeError']);
  });

  it('parsing inside an option getter keeps the outer errors', () => {
    const res = run(`
      const doc = libxml.parseXml('<r>&undefined;</r>', {
        recover: true,
        get baseUrl() { libxml.parseXml('<x/>'); return 'a.xml'; },
      });
      out(doc.errors.length);
    `);
    expectClean(res);
    expect(res.values).toEqual([1]);
    expect(res.stderr).toBe('');
  });
});
