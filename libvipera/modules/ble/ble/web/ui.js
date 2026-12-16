export function mount(api) {
  api.el.innerHTML = `
    <div class="box">
      <h3>BLE / PHONE SIDE</h3>
      <div class="row" style="margin-top:0">
        <button class="go" id="bScan">SCAN</button>
        <button class="ghost" id="bStop">STOP</button>
        <span id="bSt" style="color:var(--dim);margin-left:8px">-</span>
      </div>
      <div class="row">
        <input id="bAdvName" placeholder="advertise as… (e.g. vipera)" style="flex:1"/>
        <button class="go" id="bAdv">ADVERTISE</button>
        <button class="ghost" id="bAdvStop">STOP ADV</button>
      </div>
      <div class="kv"><span>devices seen</span><span id="bN">0</span></div>
      <table style="width:100%;border-collapse:collapse;font-size:11.5px;margin-top:6px">
        <thead><tr style="color:var(--dim);text-align:left">
          <th>addr</th><th></th><th>rssi</th><th>name</th><th>svc</th><th>mfg</th></tr></thead>
        <tbody id="bRows"></tbody>
      </table>
    </div>
    <div class="box">
      <h3>GATT</h3>
      <div class="row" style="margin-top:0">
        <input id="bAddr" placeholder="AA:BB:CC:DD:EE:FF" style="flex:1"/>
        <select id="bType"><option value="public">public</option><option value="random">random</option></select>
        <button class="go" id="bConn">CONNECT</button>
      </div>
      <div class="row">
        <button class="ghost" id="bSvc">SERVICES</button>
        <button class="ghost" id="bChr">CHARS</button>
        <button class="ghost" id="bDisc">DISCONNECT</button>
      </div>
      <div class="row">
        <input id="bH" placeholder="handle hex e.g. 002a" style="width:90px"/>
        <button class="ghost" id="bRead">READ</button>
        <input id="bW" placeholder="data hex" style="flex:1"/>
        <button class="ghost" id="bWrite">WRITE</button>
        <button class="ghost" id="bNotify">NOTIFY 10s</button>
      </div>
      <pre id="bOut" style="max-height:220px;overflow:auto;background:#0b0b0b;padding:8px;font-size:11px;white-space:pre-wrap"></pre>
    </div>`;
  const $ = id => api.el.querySelector("#" + id);
  const send = (s) => api.send("cmd", s).catch(e => api.toast(e.message === "module not running" ? "start ble first" : e.message, true));
  const out = (s) => { const p = $("bOut"); p.textContent += s + "\n"; p.scrollTop = p.scrollHeight; };

  const seen = new Map();
  const esc = s => (s || "").replace(/[<&>]/g, c => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;" }[c]));
  const bar = r => r >= -60 ? "▰▰▰" : r >= -75 ? "▰▰▱" : r >= -90 ? "▰▱▱" : "▱▱▱";
  function renderRows() {
    const rows = [...seen.values()].sort((a, b) => b.rssi - a.rssi);
    $("bN").textContent = rows.length;
    $("bRows").innerHTML = rows.map(d =>
      `<tr style="border-top:1px solid var(--line)">
        <td style="font-family:monospace;white-space:nowrap">${d.addr}</td>
        <td style="color:var(--dim)">${d.type}</td>
        <td style="white-space:nowrap">${bar(d.rssi)} ${d.rssi}</td>
        <td>${esc(d.name)}</td>
        <td style="color:var(--dim)">${esc(d.svc)}</td>
        <td style="color:var(--dim)">${esc(d.mfg)}</td></tr>`).join("");
  }
  const clean = v => (!v || v === "-") ? "" : v.trim();

  api.on("adv", m => {
    const t = m.text();
    const addr = (t.match(/^(\S+)/) || [])[1];
    if (!addr) return;
    const type = (t.match(/^\S+ (\S+)/) || [])[1] || "";
    const rssi = +((t.match(/rssi=(-?\d+)/) || [])[1] || 0);
    const name = clean((t.match(/name=(.*?) svc=/) || [])[1]);
    const svc  = clean((t.match(/svc=(.*?) mfg=/) || [])[1]);
    const mfg  = clean((t.match(/mfg=(.*)$/) || [])[1]);
    const prev = seen.get(addr) || {};
    // keep fields once seen; a later scan packet without a name must not erase it
    seen.set(addr, {
      addr, type: type || prev.type || "", rssi,
      name: name || prev.name || "",
      svc:  svc  || prev.svc  || "",
      mfg:  mfg  || prev.mfg  || "",
    });
    renderRows();
  });
  // a resolved name from GATT (0x2A00) -> attach it to the device row
  api.on("name", m => {
    const mm = m.text().match(/^(\S+)\s+(.*)$/);
    if (!mm) return;
    const d = seen.get(mm[1]); if (d) { d.name = mm[2]; renderRows(); }
  });
  api.on("status", m => { $("bSt").textContent = m.text(); out("[*] " + m.text()); });
  api.on("svc", m => out(m.text()));
  api.on("chr", m => out(m.text()));
  api.on("val", m => out(m.text()));

  $("bScan").onclick = () => { seen.clear(); renderRows(); send("scan"); };
  $("bStop").onclick = () => send("scan stop");
  $("bAdv").onclick = () => send("advertise " + ($("bAdvName").value.trim() || "vipera"));
  $("bAdvStop").onclick = () => send("advertise stop");
  $("bConn").onclick = () => { const a = $("bAddr").value.trim(); if (a) send(`connect ${a} ${$("bType").value}`); };
  $("bSvc").onclick = () => send("services");
  $("bChr").onclick = () => send("chars");
  $("bDisc").onclick = () => send("disconnect");
  $("bRead").onclick = () => { const h = $("bH").value.trim(); if (h) send("read " + h); };
  $("bWrite").onclick = () => { const h = $("bH").value.trim(), w = $("bW").value.trim(); if (h && w) send(`write ${h} ${w}`); };
  $("bNotify").onclick = () => send("notify 10");

  // clicking a scanned row fills the connect box
  $("bRows").onclick = e => { const tr = e.target.closest("tr"); if (tr) $("bAddr").value = tr.firstChild.textContent; };

  return { destroy() { send("scan stop"); } };
}
