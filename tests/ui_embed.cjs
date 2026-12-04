// The browser-only UI embedded as polyverse's editor (graph.js, "Embedded"): a host
// page frames it with ?embed, hands it a graph file, and must get the same graph
// back, from Save and when it asks. Run by `make embed-test`.
//
//   node tests/ui_embed.cjs ui/dist/index.html
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');

const page_ = path.resolve(process.argv[2]);
const host = path.join(path.dirname(page_), 'embed-host.html');
fs.writeFileSync(host, `<!DOCTYPE html><meta charset="utf-8">
<iframe id="ed" src="${path.basename(page_)}?embed" style="width:1000px;height:700px"></iframe>
<script>
  window.got = [];
  addEventListener('message', (e) => { if (e.source === ed.contentWindow) got.push(e.data); });
  function send(msg) { ed.contentWindow.postMessage(msg, '*'); }
</script>`);

let failed = 0;
function check(what, ok) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`);
    if (!ok) failed++;
}

(async () => {
    const browser = await chromium.launch();
    const p = await browser.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(e.message));
    p.on('dialog', (d) => d.accept());

    // The demo graph, as the plain browser-only page exports it.
    await p.goto('file://' + page_);
    const demo = await p.evaluate(() => graphFile());
    check('the demo graph has nodes', demo.messages.length > 10);

    await p.goto('file://' + host);
    const waitFor = (type, from) => p.waitForFunction(([t, n]) => got.slice(n).find((m) => m.type === t), [type, from]);
    await waitFor('neograph:ready', 0);
    const frame = p.frame({ url: /\?embed$/ });
    check('embedded: it starts with an empty graph', (await frame.evaluate(() => graphFile().messages.length)) === 0);
    check('embedded: the network view only explains', await frame.evaluate(() =>
        getComputedStyle(document.getElementById('network')).display === 'none'
        && getComputedStyle(document.querySelector('.embed-note')).display !== 'none'));

    // Load the demo, ask for it back.
    let n = await p.evaluate(() => got.length);
    await p.evaluate((file) => { send({ type: 'neograph:load', file }); send({ type: 'neograph:get' }); }, demo);
    let back = (await waitFor('neograph:save', n).then((h) => h.jsonValue())).file;
    check('get: the same messages come back', JSON.stringify(back.messages) === JSON.stringify(demo.messages));
    check('get: the same nodes come back', JSON.stringify(back.nodes) === JSON.stringify(demo.nodes));
    check('load: it shows the graph view', await frame.evaluate(() => document.getElementById('container').className === 'graph'));

    // An edit, saved with the graph view's own Save.
    await frame.evaluate(() => { new uiLED(300, -40); });
    n = await p.evaluate(() => got.length);
    await frame.locator('#graph .write svg').dispatchEvent('click');
    back = (await waitFor('neograph:save', n).then((h) => h.jsonValue())).file;
    check('save: the added node comes back', back.nodes.length === demo.nodes.length + 1);

    // A file it can't show: an error, and an empty graph.
    n = await p.evaluate(() => got.length);
    await p.evaluate(() => send({ type: 'neograph:load', file: { format: 'neograph-graph', version: 1, messages: ['zz'] } }));
    const err = await waitFor('neograph:error', n).then((h) => h.jsonValue());
    check('a bad file: says what is wrong', /not hex bytes/.test(err.message));
    check('a bad file: leaves an empty graph', (await frame.evaluate(() => graphFile().messages.length)) === 0);

    // null: a new, empty graph.
    await p.evaluate((file) => send({ type: 'neograph:load', file }), demo);
    await p.evaluate(() => send({ type: 'neograph:load', file: null }));
    await p.waitForTimeout(100);
    check('null: an empty graph', (await frame.evaluate(() => graphFile().messages.length)) === 0);

    // A message from another window is ignored.
    await frame.evaluate(() => window.postMessage({ type: 'neograph:load', file: null }, '*'));
    check('no page errors', errors.length === 0 || (console.log(errors), false));

    await browser.close();
    fs.unlinkSync(host);
    console.log(failed ? `ui_embed: ${failed} failed` : 'ui_embed: all passed');
    process.exit(failed ? 1 : 0);
})();
