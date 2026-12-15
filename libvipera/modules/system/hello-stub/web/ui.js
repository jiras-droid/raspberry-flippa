// hello-stub phone-side code: runs IN THE PHONE'S BROWSER, not on the Pi.
//
// This is where a real module would do its heavy lifting: decode raw
// captures the Pi published, draw charts, keep a library in localStorage,
// export files, call cloud APIs... The Pi stays a lean receiver/outputter.
//
// The phone app calls mount(api) when you open this module's sheet:
//   api.el            <div> to draw into
//   api.on(ch, fn)    subscribe to VP_PUBLISH(ch, ...) from the module ("*" = all)
//                     fn(msg): msg.bytes (Uint8Array), msg.text(), msg.json(), msg.t
//   api.send(ch, x)   deliver x (string | Uint8Array | object->JSON) to VP_RECV
//   api.state()       this module's entry from /api/state.json
//   api.recent()      messages received before the sheet was opened
//   api.toast(msg)
// Return { destroy() } to clean up (timers etc.); subscriptions are removed
// for you.

export function mount(api) {
  api.el.innerHTML = `
    <div class="box">
      <h3>HELLO-STUB / PHONE SIDE</h3>
      <div class="big" id="hsLast">-</div>
      <div style="color:var(--dim);margin:6px 0 12px">last "hello" from the Pi</div>
      <div class="row" style="margin-top:0">
        <button class="go" id="hsPing">PING THE PI</button>
      </div>
      <div class="kv"><span>round trip</span><span id="hsRtt">-</span>
                      <span>pongs</span><span id="hsN">0</span></div>
    </div>`;
  const $ = id => api.el.querySelector("#" + id);
  const last = api.recent().filter(m => m.channel === "hello").pop();
  if (last) $("hsLast").textContent = last.text();

  api.on("hello", m => { $("hsLast").textContent = m.text(); });

  let n = 0;
  api.on("pong", m => {
    // the Pi echoed our timestamp back: the phone does the math
    const sent = Number(m.text());
    if (m.text() && isFinite(sent)) $("hsRtt").textContent = (performance.now() - sent).toFixed(0) + " ms";
    $("hsN").textContent = ++n;
  });

  $("hsPing").onclick = async () => {
    try { await api.send("ping", String(performance.now())); }
    catch (e) { api.toast(e.message === "module not running" ? "start hello-stub first" : e.message, true); }
  };
  return { destroy() {} };
}
