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
