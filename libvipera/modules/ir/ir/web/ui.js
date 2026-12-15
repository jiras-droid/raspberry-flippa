// ir phone side: shows captured signals and lets you replay them.
// Decoding + a saved-remote library would live here.
export function mount(api) {
  api.el.innerHTML = `<div class="box"><h3>IR / PHONE SIDE</h3>
    <div class="big" id="irN">0</div><div style="color:var(--dim);margin:6px 0 12px">pulses captured</div>
    <div class="row" style="margin-top:0"><button class="go" id="irCap">CAPTURE 5s</button>
      <button class="ghost" id="irRep">REPLAY</button></div>
    <div class="kv"><span>status</span><span id="irS">-</span></div></div>`;
  const $ = id => api.el.querySelector("#" + id);
  api.on("capture.hdr", m => { $("irN").textContent = new Uint32Array(m.bytes.buffer, m.bytes.byteOffset, 1)[0]; });
  api.on("status", m => { $("irS").textContent = m.text(); });
  $("irCap").onclick = () => api.send("cmd", "capture 5000").catch(e => api.toast(e.message, true));
  $("irRep").onclick = () => api.send("cmd", "replay").catch(e => api.toast(e.message, true));
  return { destroy() {} };
}
