const API = "/api/v1";

let state = {
  stations: [],
  playlist: [],
  cart: [],
  sources: [],
  clocks: [],
  schedule: [],
  rotation: {},
  selectedClockId: "clk_afternoon",
  plTab: "all",
  waveform: [],
  lastTelemetry: null,
  sacEnabled: false,
  confirmResolver: null
};

async function apiGet(path) {
  try {
    const res = await fetch(API + path);
    const text = await res.text();
    let data = null;
    try { data = text ? JSON.parse(text) : null; } catch { data = null; }
    if (!res.ok) {
      return { ok: false, status: res.status, error: (data && data.error) || res.statusText || "Request failed" };
    }
    return data ?? {};
  } catch (err) {
    return { ok: false, error: err?.message || "Network error" };
  }
}

async function apiPost(path, body = {}) {
  try {
    const res = await fetch(API + path, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body)
    });
    const text = await res.text();
    let data = {};
    try { data = text ? JSON.parse(text) : {}; } catch { data = {}; }
    if (!res.ok && data.ok === undefined) {
      data.ok = false;
      data.error = data.error || res.statusText || `HTTP ${res.status}`;
    }
    return data;
  } catch (err) {
    return { ok: false, error: err?.message || "Network error" };
  }
}

function fmtMs(ms, withTenths = false) {
  const totalSec = Math.max(0, ms / 1000);
  const mins = Math.floor(totalSec / 60);
  const secs = Math.floor(totalSec % 60);
  if (!withTenths) {
    return `${String(mins).padStart(2, "0")}:${String(secs).padStart(2, "0")}`;
  }
  const tenths = Math.floor((ms % 1000) / 100);
  return `${String(mins).padStart(2, "0")}:${String(secs).padStart(2, "0")}.${tenths}`;
}

function fmtHms(ms) {
  const s = Math.floor(Math.max(0, ms) / 1000);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const sec = s % 60;
  return `${String(h).padStart(2, "0")}:${String(m).padStart(2, "0")}:${String(sec).padStart(2, "0")}`;
}

function showToast(msg) {
  const el = document.getElementById("toast");
  el.textContent = msg;
  el.classList.remove("hidden");
  clearTimeout(el._timer);
  el._timer = setTimeout(() => el.classList.add("hidden"), 2800);
}

function confirmAction(title, msg) {
  return new Promise((resolve) => {
    state.confirmResolver = resolve;
    document.getElementById("confirmTitle").textContent = title;
    document.getElementById("confirmMsg").textContent = msg;
    document.getElementById("confirmModal").classList.remove("hidden");
  });
}

document.getElementById("confirmCancel").onclick = () => {
  document.getElementById("confirmModal").classList.add("hidden");
  if (state.confirmResolver) state.confirmResolver(false);
};
document.getElementById("confirmOk").onclick = () => {
  document.getElementById("confirmModal").classList.add("hidden");
  if (state.confirmResolver) state.confirmResolver(true);
};

// Master Clock
function updateMasterClock() {
  const now = new Date();
  document.getElementById("masterClock").textContent = now.toLocaleTimeString("es-AR", { hour12: false });
  document.getElementById("masterDate").textContent = now.toLocaleDateString("es-AR", {
    weekday: "long", day: "2-digit", month: "short", year: "numeric"
  });
}
setInterval(updateMasterClock, 1000);
updateMasterClock();

// Sidebar View Switching
document.querySelectorAll("#sidebarNav .nav-item").forEach((btn) => {
  btn.addEventListener("click", () => {
    document.querySelectorAll("#sidebarNav .nav-item").forEach((b) => b.classList.remove("active"));
    btn.classList.add("active");
    const viewName = btn.dataset.view;
    document.querySelectorAll(".view").forEach((v) => v.classList.remove("active"));
    const target = document.getElementById("view-" + viewName);
    if (target) target.classList.add("active");
    loadSecondaryView(viewName);
  });
});

async function loadSecondaryView(viewName) {
  if (viewName === "rotacion") {
    state.rotation = await apiGet("/rotation");
    document.getElementById("rotationFullContainer").innerHTML = `
      <div style="display:grid;grid-template-columns:1fr 1fr;gap:12px;max-width:640px;">
        <label class="rot-item"><span>Rotación por categoría</span><input id="rfCat" type="checkbox" ${state.rotation.rotate_by_category ? "checked" : ""} /></label>
        <label class="rot-item"><span>Nivelar volumen (Loudness)</span><input id="rfLoud" type="checkbox" ${state.rotation.normalize_loudness ? "checked" : ""} /></label>
        <label class="rot-item"><span>Insertar ID automático</span><input id="rfId" type="checkbox" ${state.rotation.auto_insert_id ? "checked" : ""} /></label>
        <label class="rot-item"><span>Incluir nuevos lanzamientos</span><input id="rfNew" type="checkbox" ${state.rotation.include_new_releases ? "checked" : ""} /></label>
        <label class="rot-item"><span>Evitar repetición (horas)</span><input id="rfHours" type="number" class="select-sm" style="width:80px" value="${state.rotation.repeat_avoid_hours || 4}" /></label>
        <label class="rot-item"><span>Separación mismo artista (pistas)</span><input id="rfSep" type="number" class="select-sm" style="width:80px" value="${state.rotation.artist_separation_tracks || 2}" /></label>
      </div>
      <div><button class="btn-primary" onclick="saveFullRotation()">Guardar Reglas de Rotación</button></div>`;
  } else if (viewName === "comerciales") {
    const [list, media] = await Promise.all([apiGet("/commercials"), apiGet("/media")]);
    const mediaOpts = (media && media.length)
      ? media.map(m => `<option value="${m.id}">${m.title} (${fmtMs(m.duration_ms)})</option>`).join("")
      : `<option value="">-- Sin audios en biblioteca --</option>`;
    document.getElementById("commercialsFullContainer").innerHTML = `
      <div style="display:flex;gap:6px;margin-bottom:10px;flex-wrap:wrap;align-items:center;">
        <input id="comClient" class="select-sm" placeholder="Cliente" />
        <input id="comCamp" class="select-sm" placeholder="Campaña" />
        <input id="comTitle" class="select-sm" placeholder="Título del Spot" />
        <select id="comMediaId" class="select-sm">${mediaOpts}</select>
        <input id="comSched" type="number" class="select-sm" style="width:80px" value="10" title="Emisiones programadas" />
        <button class="btn-primary" onclick="addCommercial()">+ Programar Pauta</button>
        <button class="btn-xs btn-purple" onclick="insertCommercialBlockNow()">▶ Insertar Tanda Ahora</button>
      </div>
      <table class="pl-table">
        <thead><tr><th>Cliente</th><th>Campaña</th><th>Spot</th><th>Programados</th><th>Confirmados (Proof of Play)</th><th>Acción</th></tr></thead>
        <tbody>${list.length ? list.map(c => `<tr><td>${c.client}</td><td>${c.campaign}</td><td>${c.title}</td><td>${c.scheduled}</td><td><span class="badge badge-green">${c.confirmed}</span></td><td><button class="btn-xs btn-danger-outline" onclick="deleteCommercial('${c.id}')">✕</button></td></tr>`).join("") : `<tr><td colspan="6" style="text-align:center;color:var(--text-muted);padding:16px;">Sin pauta comercial programada. Sube tus spots en Biblioteca y prográmalos aquí.</td></tr>`}</tbody>
      </table>`;
  } else if (viewName === "biblioteca") {
    const items = await apiGet("/media");
    const q = (document.getElementById("mediaSearchInput")?.value || "").toLowerCase();
    const filtered = q ? items.filter(m => m.title.toLowerCase().includes(q) || m.artist.toLowerCase().includes(q)) : items;
    document.getElementById("mediaFullContainer").innerHTML = `
      <table class="pl-table">
        <thead><tr><th>Título</th><th>Artista</th><th>Género</th><th>Categoría</th><th>Duración</th><th>Archivo</th><th>Acciones</th></tr></thead>
        <tbody>${filtered.map(m => `<tr>
          <td>${m.title}</td><td>${m.artist}</td><td>${m.genre}</td><td>${m.category}</td>
          <td class="mono">${fmtMs(m.duration_ms)}</td>
          <td><span class="badge ${m.file_status === "ok" ? "badge-green" : "badge-red"}">${m.file_status}</span></td>
          <td style="white-space:nowrap;">
            <button class="btn-xs" onclick="pflMedia('${m.id}')">PFL</button>
            <button class="btn-xs btn-purple" onclick="queueMedia('${m.id}')">+ Cola</button>
            <button class="btn-xs btn-danger-outline" onclick="deleteMedia('${m.id}')">✕</button>
          </td>
        </tr>`).join("")}</tbody>
      </table>`;
  } else if (viewName === "grabacion") {
    const recs = await apiGet("/recordings");
    document.getElementById("recordingsFullContainer").innerHTML = `
      <table class="pl-table">
        <thead><tr><th>Archivo</th><th>Formato</th><th>Duración</th><th>Tamaño</th><th>Estado</th></tr></thead>
        <tbody>${recs.map(r => `<tr><td class="mono">${r.file_path}</td><td><span class="badge badge-violet">${r.format.toUpperCase()}</span></td><td class="mono">${fmtHms(r.duration_ms)}</td><td class="mono">${r.size_bytes} bytes</td><td><span class="badge badge-green">${r.status}</span></td></tr>`).join("")}</tbody>
      </table>`;
  } else if (viewName === "reportes") {
    const logs = await apiGet("/logs");
    document.getElementById("logsFullContainer").innerHTML = `
      <table class="pl-table">
        <thead><tr><th>Actor</th><th>Acción</th><th>Detalle</th><th>Hora</th></tr></thead>
        <tbody>${logs.map(l => `<tr><td>${l.actor}</td><td><span class="badge badge-violet">${l.action}</span></td><td>${l.detail}</td><td class="mono">${new Date(l.created_ms).toLocaleTimeString()}</td></tr>`).join("")}</tbody>
      </table>`;
  } else if (viewName === "multiestacion") {
    const sts = await apiGet("/stations");
    document.getElementById("stationsFullContainer").innerHTML = `
      <div style="display:flex;gap:6px;margin-bottom:10px;flex-wrap:wrap;">
        <input id="newStId" class="select-sm" placeholder="ID (ej. twin_hits_99)" />
        <input id="newStName" class="select-sm" placeholder="Nombre (ej. Twin Hits 99.1)" />
        <input id="newStFreq" class="select-sm" placeholder="Frecuencia (99.1 MHz)" />
        <button class="btn-primary" onclick="createStation()">+ Nueva Estación</button>
      </div>
      ${sts.map(s => `
      <div class="source-row ${s.active ? "on-air" : ""}">
        <div><div class="src-name">${s.name} (${s.network_name})</div><div class="src-sub">${s.studio_name} • Modo: ${s.automation_mode}</div></div>
        <button class="btn-xs btn-purple" onclick="switchStation('${s.id}')">${s.active ? "Activa" : "Cambiar a esta estación"}</button>
      </div>`).join("")}`;
  } else if (viewName === "configuracion") {
    const [h, plugs, toks] = await Promise.all([apiGet("/health"), apiGet("/plugins"), apiGet("/auth/tokens")]);
    document.getElementById("configFullContainer").innerHTML = `
      <div class="ss-rows" style="font-size:12px;gap:6px;margin-bottom:12px;">
        <div><strong>Versión:</strong> ${h.version}</div>
        <div><strong>Audio Backend Activo:</strong> ${h.audio_backend} (${h.sample_rate} Hz)</div>
        <div><strong>Base de Datos:</strong> SQLite3 WAL (data/twincast.db)</div>
        <div><strong>Shared Folder Control:</strong> shared_control/TwinCast/Control/Commands</div>
      </div>
      <h4 style="margin-bottom:6px;">Plugins Instalados</h4>
      ${plugs.map(p => `<div class="source-row"><div><strong>${p.name}</strong> v${p.version} (${p.author})</div><button class="btn-xs" onclick="togglePlugin('${p.id}', ${!p.enabled})">${p.enabled ? "Desactivar" : "Activar"}</button></div>`).join("")}
      <h4 style="margin:12px 0 6px;">Tokens API (RBAC)</h4>
      <div style="display:flex;gap:6px;margin-bottom:6px;">
        <input id="tokName" class="select-sm" placeholder="Nombre cliente" />
        <select id="tokRole" class="select-sm"><option value="operator">operator</option><option value="auditor">auditor</option><option value="admin">admin</option></select>
        <button class="btn-xs btn-purple" onclick="createApiToken()">Generar Token</button>
      </div>
      <div id="newTokenOut" class="mono txt-cyan" style="margin-bottom:6px;"></div>
      ${toks.map(t => `<div class="mini-row"><span>${t.name} <span class="badge badge-violet">${t.role}</span></span><span>${t.revoked ? '<span class="badge badge-red">Revocado</span>' : `<button class="btn-xs btn-danger-outline" onclick="revokeApiToken('${t.id}')">Revocar</button>`}</span></div>`).join("")}`;
  } else if (viewName === "programacion") {
    state.schedule = await apiGet("/schedule");
    document.getElementById("scheduleFullContainer").innerHTML = `
      <div style="display:flex;gap:6px;margin-bottom:8px;flex-wrap:wrap;">
        <input id="schStart" class="select-sm" placeholder="Inicio (20:00)" style="width:95px" />
        <input id="schEnd" class="select-sm" placeholder="Fin (22:00)" style="width:95px" />
        <input id="schName" class="select-sm" placeholder="Nombre del programa" />
        <select id="schMode" class="select-sm"><option value="AUTO">AUTO</option><option value="MANUAL">MANUAL</option><option value="LIVE">LIVE</option></select>
        <input id="schHost" class="select-sm" placeholder="Locutor" />
        <button class="btn-primary" onclick="addScheduleBlock()">+ Agregar Bloque</button>
      </div>
      <table class="pl-table">
        <thead><tr><th>Inicio</th><th>Fin</th><th>Programa</th><th>Modo</th><th>Locutor</th><th>Acción</th></tr></thead>
        <tbody>${state.schedule.map(b => `<tr><td class="mono">${b.start_time}</td><td class="mono">${b.end_time}</td><td>${b.name}</td><td><span class="badge badge-violet">${b.mode}</span></td><td>${b.host_name}</td><td><button class="btn-xs btn-danger-outline" onclick="delSchedule('${b.id}')">✕</button></td></tr>`).join("")}</tbody>
      </table>`;
  } else if (viewName === "relojes") {
    state.clocks = await apiGet("/clocks");
    document.getElementById("clocksFullContainer").innerHTML = state.clocks.map(c => {
      const totalMs = c.slots.reduce((a, s) => a + s.duration_ms, 0);
      return `<div style="margin-bottom:14px;border:1px solid var(--border-subtle);padding:8px;border-radius:6px;">
        <div style="display:flex;justify-content:space-between;margin-bottom:6px;">
          <strong>${c.name} (${c.time_range}) — ${c.genre_desc}</strong>
          <span class="mono txt-cyan">Total: ${fmtMs(totalMs)} / 60:00</span>
        </div>
        <table class="pl-table"><thead><tr><th>Slot</th><th>Tipo</th><th>Categoría</th><th>Duración</th><th></th></tr></thead>
        <tbody>${c.slots.map(sl => `<tr><td>${sl.label}</td><td>${sl.content_type}</td><td>${sl.category}</td><td class="mono">${fmtMs(sl.duration_ms)}</td><td><button class="btn-xs btn-danger-outline" onclick="delClockSlot('${sl.id}')">✕</button></td></tr>`).join("")}</tbody></table>
        <div style="display:flex;gap:6px;margin-top:6px;">
          <input id="slotLbl-${c.id}" class="select-sm" placeholder="Etiqueta (ej. Música A)" />
          <select id="slotType-${c.id}" class="select-sm"><option value="music">music</option><option value="jingle">jingle</option><option value="commercial">commercial</option><option value="cortina">cortina</option></select>
          <input id="slotCat-${c.id}" class="select-sm" placeholder="Categoría (Música A)" />
          <button class="btn-xs btn-purple" onclick="addClockSlot('${c.id}')">+ Slot (3m)</button>
        </div>
      </div>`;
    }).join("");
  }
}

window.pflMedia = async (id) => {
  await apiPost("/decks/deck_a/load", { media_id: id });
  await apiPost("/decks/deck_a/cue", { pfl: true });
  await apiPost("/decks/deck_a/play");
  showToast("Preescucha PFL activa en Deck A");
};
window.queueMedia = async (id) => {
  await apiPost("/playlist/insert", { media_id: id });
  refreshPlaylist();
  showToast("Agregado a Playlist de Continuidad");
};
window.deleteMedia = async (id) => {
  await apiPost("/media/delete", { id });
  loadSecondaryView("biblioteca");
};
window.addScheduleBlock = async () => {
  const r = await apiPost("/schedule", {
    clock_id: state.selectedClockId,
    start_time: document.getElementById("schStart").value,
    end_time: document.getElementById("schEnd").value,
    name: document.getElementById("schName").value,
    mode: document.getElementById("schMode").value,
    host_name: document.getElementById("schHost").value
  });
  if (!r.ok) showToast(r.error || "Error al guardar bloque");
  else { showToast("Bloque programado"); loadSecondaryView("programacion"); renderScheduleMini(); }
};
window.delSchedule = async (id) => {
  await apiPost("/schedule/delete", { id });
  loadSecondaryView("programacion");
};
window.addClockSlot = async (clockId) => {
  await apiPost("/clocks/slots", {
    clock_id: clockId,
    label: document.getElementById(`slotLbl-${clockId}`).value || "Música A",
    content_type: document.getElementById(`slotType-${clockId}`).value,
    category: document.getElementById(`slotCat-${clockId}`).value || "Música A",
    duration_ms: 180000
  });
  loadSecondaryView("relojes");
};
window.delClockSlot = async (slotId) => {
  await apiPost("/clocks/slots/delete", { slot_id: slotId });
  loadSecondaryView("relojes");
};

window.switchStation = async (id) => {
  await apiPost("/stations/switch", { station_id: id });
  await refreshAllData();
  showToast("Estación cambiada");
};
window.createStation = async () => {
  const r = await apiPost("/stations", {
    id: document.getElementById("newStId").value,
    name: document.getElementById("newStName").value,
    frequency: document.getElementById("newStFreq").value
  });
  if (r.ok) { showToast("Estación creada"); refreshStations(); loadSecondaryView("multiestacion"); }
  else showToast(r.error || "Error al crear estación");
};
window.togglePlugin = async (id, enabled) => {
  await apiPost("/plugins/toggle", { id, enabled });
  loadSecondaryView("configuracion");
};
window.createApiToken = async () => {
  const r = await apiPost("/auth/tokens", {
    name: document.getElementById("tokName").value || "Cliente",
    role: document.getElementById("tokRole").value
  });
  if (r.ok) {
    document.getElementById("newTokenOut").textContent = "Token generado (cópialo ahora): " + r.token;
    loadSecondaryView("configuracion");
  }
};
window.revokeApiToken = async (id) => {
  await apiPost("/auth/tokens/revoke", { id });
  showToast("Token revocado");
  loadSecondaryView("configuracion");
};
window.addCommercial = async () => {
  const mediaId = document.getElementById("comMediaId")?.value || "";
  if (!mediaId) {
    showToast("Selecciona un audio real de la biblioteca para programar el spot");
    return;
  }
  const r = await apiPost("/commercials", {
    client: document.getElementById("comClient").value || "Anunciante",
    campaign: document.getElementById("comCamp").value || "Campaña",
    title: document.getElementById("comTitle").value || "Spot Comercial",
    media_id: mediaId,
    scheduled: parseInt(document.getElementById("comSched").value || "10", 10)
  });
  if (r.ok) {
    showToast("Spot comercial programado");
    loadSecondaryView("comerciales");
  } else {
    showToast(r.error || "Error al programar spot");
  }
};

// Load Data
async function refreshStations() {
  const res = await apiGet("/stations");
  state.stations = Array.isArray(res) ? res : [];
  const sel = document.getElementById("stationSelect");
  sel.innerHTML = state.stations.map(s => `<option value="${s.id}" ${s.active ? "selected" : ""}>${s.name}</option>`).join("");
  const active = state.stations.find(s => s.active) || state.stations[0];
  if (active) {
    document.getElementById("modeLabel").textContent = active.automation_mode;
    document.getElementById("sideAutoState").textContent = active.automation_mode;
    document.getElementById("sideStationName").textContent = active.name;
    document.getElementById("npStationName").textContent = active.name;
    document.getElementById("studioBadge").textContent = active.studio_name;
    document.getElementById("masterTz").textContent = active.timezone || "UTC";
    document.getElementById("networkSelect").innerHTML = `<option>${active.network_name || "TwinCast Network"}</option>`;
  }
}

window.setPlTab = (tab) => {
  state.plTab = tab;
  document.getElementById("tabPlAll").className = tab === "all" ? "btn-xs btn-purple" : "btn-xs";
  document.getElementById("tabPlUpcoming").className = tab === "upcoming" ? "btn-xs btn-purple" : "btn-xs";
  refreshPlaylist();
};

async function refreshPlaylist() {
  const res = await apiGet("/playlist");
  state.playlist = Array.isArray(res) ? res : [];
  const playingIdx = state.playlist.findIndex(x => x.status === "playing");
  const nextIdx = state.playlist.findIndex((x, i) => i > playingIdx && (x.status === "queued" || x.status === "prepared" || x.status === "locked"));
  const rows = state.plTab === "upcoming"
    ? state.playlist.filter(p => p.status === "queued" || p.status === "prepared" || p.status === "locked")
    : state.playlist;
  document.getElementById("playlistCountLbl").textContent = `${rows.length} elementos`;
  const tbody = document.getElementById("playlistBody");
  tbody.innerHTML = rows.map((p) => {
    const origIdx = state.playlist.indexOf(p);
    let badgeClass = "badge-muted";
    let statusLabel = "En cola";
    if (p.status === "playing") { badgeClass = "badge-green"; statusLabel = "EN AIRE"; }
    else if (p.status === "played") { badgeClass = "badge-muted"; statusLabel = "Emitido"; }
    else if (origIdx === nextIdx || p.status === "prepared") { badgeClass = "badge-violet"; statusLabel = "Próximo"; }
    if (p.status === "error") { badgeClass = "badge-red"; statusLabel = "Error"; }
    return `<tr class="${p.status === "playing" ? "row-playing" : ""}">
      <td class="mono">${String(p.position).padStart(4, "0")}</td>
      <td class="mono">${p.scheduled_time}</td>
      <td><span class="badge badge-cyan">${p.content_type.toUpperCase()}</span></td>
      <td>${p.title} ${p.is_locked ? "🔒" : ""}</td>
      <td class="mono">${fmtMs(p.duration_ms)}</td>
      <td><span class="badge ${badgeClass}">${statusLabel}</span></td>
      <td style="white-space:nowrap;">
        <button class="btn-xs" title="Reproducir ahora" onclick="playPlItem('${p.id}')">▶</button>
        <button class="btn-xs" title="Subir" onclick="movePlItem('${p.id}', ${Math.max(1, p.position - 1)})">↑</button>
        <button class="btn-xs" title="Bajar" onclick="movePlItem('${p.id}', ${p.position + 1})">↓</button>
        <button class="btn-xs" onclick="toggleLock('${p.id}', ${!p.is_locked})">${p.is_locked ? "🔓" : "🔒"}</button>
        <button class="btn-xs btn-danger-outline" title="Eliminar" onclick="deletePlItem('${p.id}')">✕</button>
      </td>
    </tr>`;
  }).join("");
}

window.playPlItem = async (id) => { await apiPost("/playlist/play-item", { item_id: id }); };
window.movePlItem = async (id, pos) => {
  const r = await apiPost("/playlist/move", { item_id: id, position: pos });
  if (!r.ok) showToast(r.error || "Elemento bloqueado");
  refreshPlaylist();
};
window.deletePlItem = async (id) => {
  const r = await apiPost("/playlist/delete", { item_id: id });
  if (!r.ok) showToast(r.error || "No se puede eliminar un elemento bloqueado");
  refreshPlaylist();
};

window.toggleLock = async (id, locked) => {
  await apiPost("/playlist/lock", { item_id: id, locked });
  refreshPlaylist();
};

async function refreshCart() {
  const res = await apiGet("/cart");
  state.cart = Array.isArray(res) ? res : [];
  renderCart();
}

function renderCart() {
  const bank = parseInt(document.getElementById("cartBankSelect")?.value || "0", 10);
  const filter = document.getElementById("cartFilterSelect").value;
  let items = state.cart.filter(p => (p.bank ?? 0) === bank);
  if (filter !== "Todos") items = items.filter(p => p.category === filter);
  const grid = document.getElementById("cartGrid");
  if (items.length === 0) {
    grid.innerHTML = `<div style="grid-column:1/-1;padding:18px;text-align:center;color:var(--text-muted);font-size:12px;">
      Sin efectos en este banco. Importa audios en Biblioteca y usa <strong>+ Asignar Pad</strong> para cargar tus propios SFX.
    </div>`;
    return;
  }
  grid.innerHTML = items.map(p => `
    <button class="cart-pad" id="pad-${p.id}" style="background:${p.color};" onclick="triggerPad('${p.id}')">
      <span class="cart-pad-lbl">▶ ${p.label}</span>
      <span class="cart-pad-key">${p.shortcut || ""}</span>
    </button>
  `).join("");
}

window.assignCartPadPrompt = async () => {
  const media = await apiGet("/media");
  if (!media || media.length === 0) {
    showToast("Primero sube o escanea audios en Biblioteca Media");
    return;
  }
  const listStr = media.slice(0, 12).map((m, idx) => `${idx + 1}. ${m.title} (${m.id})`).join("\n");
  const choice = window.prompt(`Elige el número o ID del audio para el Pad:\n${listStr}`, "1");
  if (!choice) return;
  let sel = media[parseInt(choice, 10) - 1] || media.find(m => m.id === choice.trim());
  if (!sel) { showToast("Audio no encontrado"); return; }
  const label = window.prompt("Etiqueta del Pad:", sel.title) || sel.title;
  const bank = parseInt(document.getElementById("cartBankSelect")?.value || "0", 10);
  const slot = state.cart.filter(p => (p.bank ?? 0) === bank).length;
  const colors = ["#EF4444", "#F59E0B", "#10B981", "#3B82F6", "#8B5CF6", "#EC4899"];
  const res = await apiPost("/cart/assign", {
    media_id: sel.id,
    label,
    bank,
    slot,
    category: "SFX",
    color: colors[slot % colors.length],
    shortcut: slot < 12 ? `F${slot + 1}` : ""
  });
  if (res.ok) {
    showToast(`Pad "${label}" asignado`);
    refreshCart();
  } else {
    showToast(res.error || "Error al asignar pad");
  }
};

window.triggerPad = async (padId) => {
  const res = await apiPost("/cart/trigger", { pad_id: padId });
  if (!res.ok) showToast(res.error || "Error al disparar cartuchera");
};

async function refreshSources() {
  state.sources = await apiGet("/sources");
  const list = document.getElementById("sourcesList");
  if (!state.sources || state.sources.length === 0) {
    list.innerHTML = `<div style="padding:14px;text-align:center;color:var(--text-muted);font-size:12px;">
      Sin enlaces configurados. Pulsa <strong>+ Fuente</strong> para agregar un enlace RTP/Opus, SRT, TCP PCM o RTMP real.
    </div>`;
    return;
  }
  list.innerHTML = state.sources.map(s => {
    const cls = s.status === "on_air" ? "on-air" : (s.status === "cued" ? "cued" : "");
    const badgeCls = s.status === "on_air" ? "badge-green" : (s.status === "cued" ? "badge-cyan" : "badge-muted");
    return `<div class="source-row ${cls}">
      <div class="src-info">
        <div class="src-name">${s.name}</div>
        <div class="src-sub">${s.endpoint} • ${s.latency_ms} ms</div>
      </div>
      <div class="src-actions">
        <label style="font-size:9px;display:flex;align-items:center;gap:2px;" title="Auto Failover">
          <input type="checkbox" ${s.auto_failover ? "checked" : ""} onchange="toggleFailover('${s.id}', this.checked)" />Failover
        </label>
        <span class="badge ${badgeCls}">${s.status.toUpperCase()}</span>
        <button class="btn-xs" onclick="cueSource('${s.id}')">CUE</button>
        <button class="btn-xs" onclick="standbySource('${s.id}')">STANDBY</button>
        <button class="btn-xs" onclick="toAirSource('${s.id}')">TO AIR</button>
        <button class="btn-xs btn-purple" onclick="swapSource('${s.id}')">SWAP TO AIR</button>
      </div>
    </div>`;
  }).join("");
}

window.toggleFailover = async (id, enabled) => {
  await apiPost("/sources/failover", { source_id: id, enabled });
  showToast("Auto-Failover actualizado");
};

window.cueSource = async (id) => {
  await apiPost("/sources/cue", { source_id: id });
  refreshSources();
  showToast("Fuente en preescucha (CUE)");
};
window.standbySource = async (id) => {
  const r = await apiPost("/sources/standby", { source_id: id });
  if (!r.ok) showToast(r.error || "Error al poner en STANDBY");
  else showToast("Fuente en STANDBY");
  refreshSources();
};
window.toAirSource = async (id) => {
  const res = await apiPost("/sources/to-air", { source_id: id });
  if (!res.ok) showToast(res.error || "Error al enviar fuente al aire");
  else showToast("Fuente enviada AL AIRE");
  refreshSources();
};

window.swapSource = async (id) => {
  const res = await apiPost("/sources/swap-to-air", { source_id: id });
  if (!res.ok) showToast(res.error || "Error al conmutar fuente");
  else showToast("Fuente conmutada AL AIRE");
  refreshSources();
};

window.createSourcePrompt = async () => {
  const name = window.prompt("Nombre del enlace/fuente (ej. Satélite 1 o Streaming Icecast):", "Enlace Broadcast");
  if (!name) return;
  const proto = window.prompt("Tipo/Protocolo (audio_input, shoutcast, icecast, rtp_opus, rtp_pcm, tcp_pcm, srt, rtmp, qpsk):", "shoutcast") || "shoutcast";
  const chKey = window.prompt("Canal de mezclador (sat, ip1, ip2, mic1, mic2, pc):", proto === "qpsk" ? "sat" : "ip1") || "ip1";
  const endpoint = proto === "audio_input"
    ? "default"
    : (window.prompt("URL de streaming, URI SRT o puerto (ej. http://host:8000/stream o 5004):", "http://") || "5004");
  const res = await apiPost("/sources/create", {
    name,
    type: proto === "qpsk" ? "satellite" : proto,
    channel_key: chKey,
    endpoint: endpoint.includes("://") || proto === "audio_input" ? endpoint : `${proto}://0.0.0.0:${endpoint}`
  });
  if (res.ok) {
    let portNum = 5004;
    if (/^\d+$/.test(endpoint.trim())) {
      portNum = parseInt(endpoint.trim(), 10);
    } else {
      const m = endpoint.match(/:(\d{2,5})(?:\/|$)/);
      if (m) portNum = parseInt(m[1], 10);
    }
    const conn = await apiPost("/sources/connect", { source_id: res.id, protocol: proto, endpoint, port: portNum });
    if (!conn.ok) {
      showToast(`Fuente creada, pero conexión pendiente: ${conn.error || "Error de conexión"}`);
    } else {
      showToast(`Fuente "${name}" conectada en canal ${chKey}`);
    }
    refreshSources();
  } else {
    showToast(res.error || "Error al crear fuente");
  }
};

window.insertCommercialBlockNow = async () => {
  const r = await apiPost("/commercials/insert-block", {});
  if (r.ok) {
    showToast(`Tanda insertada: ${r.inserted} spots en cola`);
    refreshPlaylist();
  } else {
    showToast(r.error || "Sin spots activos para insertar");
  }
};

window.deleteCommercial = async (id) => {
  const r = await apiPost("/commercials/delete", { id });
  if (r.ok) showToast("Spot eliminado");
  else showToast(r.error || "No se pudo eliminar el spot");
  loadSecondaryView("comerciales");
};

window.triggerHthNow = async () => {
  const r = await apiPost("/hth/announce", {});
  if (r.ok) showToast("Hora HTH anunciada al aire");
  else showToast(r.error || "Configura la carpeta HTH en Setup");
};

window.openSetupModal = async () => {
  const s = await apiGet("/station/setup");
  document.getElementById("setupName").value = s.station_name || "";
  document.getElementById("setupFreq").value = s.frequency || "";
  document.getElementById("setupMusicDir").value = s.music_base_dir || "";
  document.getElementById("setupHthDir").value = s.hth_folder || "";
  document.getElementById("setupHthEn").checked = !!s.hth_enabled;
  document.getElementById("setupNpPath").value = s.nowplaying_path || "data/nowplaying.txt";
  document.getElementById("setupModal").classList.remove("hidden");
};

window.closeSetupModal = () => {
  document.getElementById("setupModal").classList.add("hidden");
};

window.saveStationSetup = async () => {
  const r = await apiPost("/station/setup", {
    station_name: document.getElementById("setupName").value.trim(),
    frequency: document.getElementById("setupFreq").value.trim(),
    music_base_dir: document.getElementById("setupMusicDir").value.trim(),
    hth_folder: document.getElementById("setupHthDir").value.trim(),
    hth_enabled: document.getElementById("setupHthEn").checked,
    nowplaying_path: document.getElementById("setupNpPath").value.trim()
  });
  if (r.ok) {
    closeSetupModal();
    showToast(`Configuración guardada (${r.imported || 0} audios importados por categoría)`);
    refreshAllData();
  } else {
    showToast(r.error || "Error al guardar configuración");
  }
};

async function refreshClocksAndSchedule() {
  state.clocks = await apiGet("/clocks");
  state.schedule = await apiGet("/schedule");
  renderClocksMini();
  renderScheduleMini();
}

function renderClocksMini() {
  const list = document.getElementById("clocksMiniList");
  list.innerHTML = state.clocks.map(c => `
    <div class="mini-row ${c.id === state.selectedClockId ? "active" : ""}" onclick="selectClock('${c.id}')">
      <div><strong>${c.name}</strong><div style="color:var(--text-muted)">${c.time_range}</div></div>
      <span>▶</span>
    </div>
  `).join("");
  const sel = state.clocks.find(c => c.id === state.selectedClockId) || state.clocks[0];
  if (sel) {
    document.getElementById("clockEditorTitle").textContent = `Editor: ${sel.name}`;
    document.getElementById("clockSlotsMini").innerHTML = sel.slots.map(sl => `
      <div class="mini-row">
        <span><strong class="txt-cyan">${sl.content_type.toUpperCase()}</strong> ${sl.label}</span>
        <span style="display:flex;gap:4px;align-items:center;">
          <span class="mono">${fmtMs(sl.duration_ms)}</span>
          <button class="btn-xs btn-danger-outline" onclick="delClockSlotMini('${sl.id}')">✕</button>
        </span>
      </div>
    `).join("");
  }
}

window.delClockSlotMini = async (slotId) => {
  await apiPost("/clocks/slots/delete", { slot_id: slotId });
  refreshClocksAndSchedule();
};

window.openDeckLoad = async (deckId) => {
  const res = await apiGet("/media");
  const items = Array.isArray(res) ? res : [];
  if (!items.length) {
    showToast("Biblioteca vacía. Importa o sube audios primero.");
    return;
  }
  const idx = (deckId === "deck_a" ? 0 : Math.min(1, items.length - 1));
  const names = items.slice(0, 20).map((m, i) => `${i + 1}: ${m.title}`).join("\n");
  const choice = prompt(`Cargar en ${deckId.toUpperCase()} (ingresa número 1-${items.length}):\n${names}`, String(idx + 1));
  const pick = parseInt(choice || "", 10) - 1;
  if (!isNaN(pick) && items[pick]) {
    const lr = await apiPost(`/decks/${deckId}/load`, { media_id: items[pick].id });
    if (lr.ok) showToast(`Cargado en ${deckId.toUpperCase()}: ${items[pick].title}`);
    else showToast(lr.error || "Error al cargar pista");
  }
};

window.selectClock = (id) => {
  state.selectedClockId = id;
  renderClocksMini();
};

function renderScheduleMini() {
  document.getElementById("scheduleMiniList").innerHTML = state.schedule.map(b => `
    <div class="mini-row">
      <span class="mono">${b.start_time}-${b.end_time}</span>
      <strong>${b.name}</strong>
      <span class="badge badge-violet">${b.mode}</span>
    </div>
  `).join("");
}

async function refreshRotation() {
  state.rotation = await apiGet("/rotation");
  const cont = document.getElementById("rotationMiniList");
  const items = [
    { key: "rotate_by_category", label: "Rotación por categoría" },
    { key: "normalize_loudness", label: "Nivelar volumen (Loudness)" },
    { key: "auto_insert_id", label: "Insertar ID automático" },
    { key: "include_new_releases", label: "Incluir nuevos lanzamientos" }
  ];
  cont.innerHTML = items.map(it => `
    <label class="rot-item">
      <span>${it.label}</span>
      <input type="checkbox" ${state.rotation[it.key] ? "checked" : ""} onchange="toggleRotation('${it.key}', this.checked)" />
    </label>
  `).join("") + `<div class="rot-item"><span>Separación artista:</span><strong class="mono">${state.rotation.artist_separation_tracks || 2} pistas</strong></div>`;
}

window.toggleRotation = async (key, val) => {
  await apiPost("/rotation", { [key]: val });
  showToast("Regla de rotación guardada en SQLite");
};
window.saveFullRotation = async () => {
  await apiPost("/rotation", {
    rotate_by_category: document.getElementById("rfCat").checked,
    normalize_loudness: document.getElementById("rfLoud").checked,
    auto_insert_id: document.getElementById("rfId").checked,
    include_new_releases: document.getElementById("rfNew").checked,
    repeat_avoid_hours: parseInt(document.getElementById("rfHours").value || "4", 10),
    artist_separation_tracks: parseInt(document.getElementById("rfSep").value || "2", 10)
  });
  refreshRotation();
  showToast("Reglas de rotación guardadas");
};

// Mixer rendering (built once, updated via telemetry)
let mixerBuilt = false;
function buildOrUpdateMixer(channels) {
  const container = document.getElementById("mixerStrips");
  if (!mixerBuilt) {
    container.innerHTML = channels.map(ch => `
      <div class="mix-strip ${ch.key === "air" ? "air-strip" : ""}" id="strip-${ch.key}">
        <span class="mix-lbl">${ch.label}</span>
        <div class="mix-fader-wrap">
          <div class="mix-meter-bar"><div class="mix-meter-fill" id="meter-${ch.key}"></div></div>
          <input type="range" class="mix-slider" min="-60" max="6" step="0.5" value="${ch.fader_db}"
                 oninput="onFaderMove('${ch.key}', this.value)" />
        </div>
        <span class="mix-db mono" id="db-${ch.key}">${ch.fader_db.toFixed(1)}</span>
        <div class="mix-btns">
          <button class="mix-btn ${ch.muted ? "muted" : ""}" id="mute-${ch.key}" onclick="toggleMute('${ch.key}', ${!ch.muted})">M</button>
          <button class="mix-btn ${ch.pfl ? "pfl" : ""}" id="pfl-${ch.key}" onclick="togglePfl('${ch.key}', ${!ch.pfl})">P</button>
        </div>
      </div>
    `).join("");
    mixerBuilt = true;
  } else {
    channels.forEach(ch => {
      const m = document.getElementById(`meter-${ch.key}`);
      if (m) {
        const pct = Math.max(0, Math.min(100, ((ch.peak_l_db + 60) / 60) * 100));
        m.style.height = pct + "%";
      }
      const slider = document.querySelector(`#strip-${ch.key} .mix-slider`);
      if (slider && document.activeElement !== slider) {
        slider.value = ch.fader_db;
        const dbEl = document.getElementById(`db-${ch.key}`);
        if (dbEl) dbEl.textContent = ch.fader_db.toFixed(1);
      }
      const muteBtn = document.getElementById(`mute-${ch.key}`);
      if (muteBtn) {
        muteBtn.className = `mix-btn ${ch.muted ? "muted" : ""}`;
        muteBtn.onclick = () => toggleMute(ch.key, !ch.muted);
      }
      const pflBtn = document.getElementById(`pfl-${ch.key}`);
      if (pflBtn) {
        pflBtn.className = `mix-btn ${ch.pfl ? "pfl" : ""}`;
        pflBtn.onclick = () => togglePfl(ch.key, !ch.pfl);
      }
    });
  }
}

window.onFaderMove = async (key, val) => {
  const num = parseFloat(val);
  document.getElementById(`db-${key}`).textContent = num.toFixed(1);
  await apiPost("/mixer/channel", { key, fader_db: num });
};
window.toggleMute = async (key, muted) => {
  await apiPost("/mixer/channel", { key, muted });
};
window.togglePfl = async (key, pfl) => {
  await apiPost("/mixer/channel", { key, pfl });
};

// Canvas Renderers (Real Waveform, Real VU Meter, Real FFT Spectrum)
function drawWaveform(peaks, progressFrac) {
  const canvas = document.getElementById("waveformCanvas");
  const ctx = canvas.getContext("2d");
  const w = canvas.width, h = canvas.height;
  ctx.clearRect(0, 0, w, h);
  if (!peaks || peaks.length === 0) return;
  const barW = w / peaks.length;
  for (let i = 0; i < peaks.length; i++) {
    const val = Math.max(0.08, peaks[i]);
    const barH = val * (h - 4);
    const x = i * barW;
    const y = (h - barH) / 2;
    ctx.fillStyle = (i / peaks.length) <= progressFrac ? "#A78BFA" : "#37415B";
    ctx.fillRect(x, y, Math.max(1, barW - 1), barH);
  }
}

function drawVuMeter(peakL, peakR) {
  const canvas = document.getElementById("mainVuCanvas");
  const ctx = canvas.getContext("2d");
  const w = canvas.width, h = canvas.height;
  ctx.clearRect(0, 0, w, h);

  const segs = 12;
  const drawCol = (x, db) => {
    const norm = Math.max(0, Math.min(1, (db + 48) / 48));
    const lit = Math.round(norm * segs);
    const segH = (h - 14) / segs;
    for (let i = 0; i < segs; i++) {
      const y = h - 12 - (i + 1) * segH;
      if (i < lit) {
        ctx.fillStyle = i >= 10 ? "#EF4444" : (i >= 7 ? "#F59E0B" : "#22C55E");
      } else {
        ctx.fillStyle = "#1E2536";
      }
      ctx.fillRect(x, y, 20, segH - 2);
    }
  };
  drawCol(10, peakL);
  drawCol(36, peakR);
  ctx.fillStyle = "#6F7A8E";
  ctx.font = "8px monospace";
  ["0", "-6", "-12", "-24", "-36"].forEach((lbl, idx) => {
    ctx.fillText(lbl, 58, 10 + idx * 12);
  });
  ctx.fillStyle = "#A0A9BA";
  ctx.font = "9px monospace";
  ctx.fillText("L", 17, h - 2);
  ctx.fillText("R", 43, h - 2);
}

function drawSpectrum(bands) {
  const canvas = document.getElementById("spectrumCanvas");
  const ctx = canvas.getContext("2d");
  const w = canvas.width, h = canvas.height;
  ctx.clearRect(0, 0, w, h);
  if (!bands || bands.length === 0) return;
  const bw = w / bands.length;
  const segs = 10;
  const segH = (h - 4) / segs;
  for (let i = 0; i < bands.length; i++) {
    const lit = Math.max(0, Math.min(segs, Math.round(bands[i] * segs)));
    for (let s = 0; s < lit; s++) {
      const y = h - 2 - (s + 1) * segH;
      ctx.fillStyle = s >= 8 ? "#A78BFA" : (i > 16 ? "#6366F1" : "#22D3EE");
      ctx.fillRect(i * bw + 1, y, Math.max(2, bw - 2), Math.max(2, segH - 2));
    }
  }
}

// Apply Real-Time Telemetry from WebSocket
function applyTelemetry(t) {
  state.lastTelemetry = t;
  // On Air Badge (ONLY when AudioEngine confirms emission)
  const badge = document.getElementById("onAirBadge");
  const sideBadge = document.getElementById("sideOnAirBadge");
  if (t.on_air) {
    badge.className = "onair-badge live";
    document.getElementById("onAirText").textContent = "EN AIRE";
    sideBadge.className = "ss-air live";
    sideBadge.textContent = "● En Aire";
  } else {
    badge.className = "onair-badge off";
    document.getElementById("onAirText").textContent = "ESPERA";
    sideBadge.className = "ss-air";
    sideBadge.textContent = "● Espera";
  }

  document.getElementById("modeLabel").textContent = t.automation_mode;
  document.getElementById("sideAutoState").textContent = t.automation_mode;
  document.getElementById("sideEngineName").textContent = t.audio_backend;

  // Main Deck
  const m = t.main;
  document.getElementById("npArtist").textContent = m.artist || "Sin artista";
  document.getElementById("npTitle").textContent = m.title || "TwinCast Listo";
  document.getElementById("npMeta").textContent = `${t.sample_rate || 44100} Hz • Stereo • ${t.audio_backend || "PCM"}`;
  const playingRow = state.playlist.find(p => p.status === "playing");
  document.getElementById("npGenreSub").textContent = playingRow ? playingRow.category : "Continuidad";
  document.getElementById("npElapsed").textContent = fmtMs(m.position_ms, true);
  document.getElementById("npRemaining").textContent = fmtMs(Math.max(0, m.duration_ms - m.position_ms), true);
  document.getElementById("btnPlayPause").textContent = m.state === "playing" ? "⏸" : "▶";
  state.sacEnabled = !!m.stop_after_current;
  document.getElementById("btnSac").classList.toggle("active-flag", state.sacEnabled);
  const prog = m.duration_ms > 0 ? m.position_ms / m.duration_ms : 0;
  drawWaveform(m.waveform, prog);

  // Aux Decks
  const da = t.deck_a, db = t.deck_b;
  document.getElementById("deckATitle").textContent = da.title || "Deck A";
  document.getElementById("deckAArtist").textContent = da.artist || "--";
  document.getElementById("deckATime").textContent = `${fmtMs(da.position_ms)} / ${fmtMs(da.duration_ms)}`;
  document.getElementById("deckAProg").style.width = (da.duration_ms > 0 ? (da.position_ms / da.duration_ms) * 100 : 0) + "%";

  document.getElementById("deckBTitle").textContent = db.title || "Deck B";
  document.getElementById("deckBArtist").textContent = db.artist || "--";
  document.getElementById("deckBTime").textContent = `${fmtMs(db.position_ms)} / ${fmtMs(db.duration_ms)}`;
  document.getElementById("deckBProg").style.width = (db.duration_ms > 0 ? (db.position_ms / db.duration_ms) * 100 : 0) + "%";

  // Active Cart Pads
  document.querySelectorAll(".cart-pad").forEach(el => el.classList.remove("playing"));
  (t.active_pads || []).forEach(pid => {
    const el = document.getElementById("pad-" + pid);
    if (el) el.classList.add("playing");
  });

  // Meters & FFT
  drawVuMeter(t.meters.peak_l_db, t.meters.peak_r_db);
  drawSpectrum(t.meters.spectrum);
  document.getElementById("monRmsDb").textContent = t.meters.rms_l_db.toFixed(1) + " dB";
  document.getElementById("monPeakDb").textContent = t.meters.peak_l_db.toFixed(1) + " dB";

  // Mixer
  if (t.mixer) buildOrUpdateMixer(t.mixer);

  // Recording
  const recEl = document.getElementById("recStatusBadge");
  recEl.className = `rec-status ${t.recording.active ? "active" : ""}`;
  recEl.textContent = t.recording.active ? (t.recording.paused ? "⏸ Pausada" : "● En curso") : "● En espera";
  document.getElementById("recTimer").textContent = fmtHms(t.recording.duration_ms);
  document.getElementById("sbRec").textContent = t.recording.active ? `Grabando (${fmtHms(t.recording.duration_ms)})` : "Inactiva";

  // Status bar
  document.getElementById("sbCpu").textContent = t.cpu + "%";
  document.getElementById("sbRam").textContent = t.ram + "%";
  document.getElementById("sbDisk").textContent = t.disk + "%";
  const activeSrcs = state.sources.filter(s => s.status !== "disconnected" && s.status !== "no_signal").length;
  document.getElementById("sbLinks").textContent = `${activeSrcs}/${state.sources.length}`;
  const sat = state.sources.find(s => s.type === "satellite");
  document.getElementById("sbSat").textContent = sat ? sat.status.toUpperCase() : "N/D";
  document.getElementById("sbAudio").textContent = `${t.audio_backend} (${t.sample_rate} Hz)`;
  document.getElementById("sbUnderruns").textContent = t.underruns;
}

// WebSocket Connection
function connectWebSocket() {
  const proto = location.protocol === "https:" ? "wss:" : "ws:";
  const ws = new WebSocket(`${proto}//${location.host}/ws`);
  ws.onopen = () => {
    document.getElementById("wsDot").className = "dot dot-green";
    document.getElementById("wsStatusText").textContent = "Motor Conectado";
    const ss = document.getElementById("sideSysState");
    ss.textContent = "Operativo"; ss.className = "txt-green";
  };
  ws.onmessage = (ev) => {
    try {
      const msg = JSON.parse(ev.data);
      if (msg.event === "engine.telemetry") {
        applyTelemetry(msg.data);
      } else if (msg.event === "playlist.updated" || msg.event === "playback.started") {
        refreshPlaylist();
      } else if (msg.event === "source.on_air" || msg.event === "source.cued") {
        refreshSources();
      }
    } catch {}
  };
  ws.onclose = () => {
    document.getElementById("wsDot").className = "dot dot-red";
    document.getElementById("wsStatusText").textContent = "Reconectando...";
    const ss = document.getElementById("sideSysState");
    ss.textContent = "Desconectado"; ss.className = "txt-red";
    setTimeout(connectWebSocket, 1500);
  };
}

// Button Bindings
document.getElementById("btnPlayPause").onclick = async () => {
  const isPlaying = state.lastTelemetry?.main?.state === "playing";
  const r = await apiPost(isPlaying ? "/playback/pause" : "/playback/play");
  if (!r.ok) showToast(r.error || "Sin pistas en cola para reproducir");
};
document.getElementById("btnStop").onclick = async () => {
  if (await confirmAction("Detener Emisión", "¿Confirmas detener la reproducción principal al aire?")) {
    await apiPost("/playback/stop");
  }
};
document.getElementById("btnPrev").onclick = () => apiPost("/playback/seek", { position_ms: 0 });
document.getElementById("btnNext").onclick = async () => {
  const r = await apiPost("/playback/next");
  if (!r.ok) showToast(r.error || "No hay siguiente pista en cola");
};
document.getElementById("btnFade").onclick = async () => {
  const r = await apiPost("/playback/fade");
  if (!r.ok) showToast(r.error || "No hay pista activa para fade");
};
document.getElementById("btnSegue").onclick = async () => {
  const r = await apiPost("/playback/segue");
  if (!r.ok) showToast(r.error || "No hay siguiente pista para crossfade");
};
document.getElementById("btnSac").onclick = async () => {
  state.sacEnabled = !state.sacEnabled;
  await apiPost("/playback/stop-after-current", { enabled: state.sacEnabled });
  document.getElementById("btnSac").classList.toggle("active-flag", state.sacEnabled);
};

document.getElementById("modeToggleBtn").onclick = async () => {
  const curr = document.getElementById("modeLabel").textContent;
  const nextMode = curr === "AUTO" ? "MANUAL" : "AUTO";
  await apiPost("/automation/mode", { mode: nextMode });
  showToast(`Modo cambiado a ${nextMode} (sin cortar audio)`);
};

document.getElementById("stationSelect").onchange = (e) => window.switchStation(e.target.value);
document.getElementById("cartBankSelect").onchange = renderCart;
document.getElementById("cartFilterSelect").onchange = renderCart;
document.getElementById("btnStopAllCart").onclick = () => apiPost("/cart/stop", {});
document.getElementById("btnRefreshPlaylist").onclick = refreshPlaylist;

document.querySelectorAll(".deck-controls button[data-act]").forEach((btn) => {
  btn.onclick = () => {
    const deck = btn.dataset.deck;
    const act = btn.dataset.act;
    apiPost(`/decks/${deck}/${act}`, { pfl: true });
  };
});

document.getElementById("btnRecWav").onclick = async () => {
  const res = await apiPost("/recording/start", { format: "wav" });
  showToast(res.ok ? "Grabación WAV iniciada" : res.error);
};
document.getElementById("btnRecMp3").onclick = async () => {
  const res = await apiPost("/recording/start", { format: "mp3" });
  showToast(res.ok ? "Grabación MP3 iniciada" : res.error);
};
document.getElementById("btnRecPause").onclick = () => apiPost("/recording/pause", { paused: !(state.lastTelemetry?.recording?.paused) });
document.getElementById("btnRecStop").onclick = async () => {
  const res = await apiPost("/recording/stop");
  if (res.file_path) showToast(`Grabación guardada: ${res.file_path} (${res.bytes} bytes)`);
};

async function runPlaylistGen(apply = true) {
  const mode = document.getElementById("pmModeQuick").value;
  const genre = document.getElementById("pmGenreQuick").value;
  const dur = parseInt(document.getElementById("pmDurQuick").value, 10);
  const res = await apiPost("/playlist/generate", {
    mode, genre, clock_id: state.selectedClockId, duration_min: dur, apply
  });
  document.getElementById("pmQuickStatus").textContent = res.ok
    ? `Generados ${res.count} ítems (${fmtMs(res.total_duration_ms)})`
    : "Sin resultados";
  if (res.diagnostics) {
    document.getElementById("pmDiagnosticsContainer").innerHTML = `
      <table class="pl-table">
        <thead><tr><th>Elemento</th><th>Estado</th><th>Diagnóstico</th></tr></thead>
        <tbody>${res.diagnostics.map(d => `<tr><td>${d.title}</td><td><span class="badge ${d.selected ? "badge-green" : "badge-muted"}">${d.selected ? "Seleccionado" : "Descartado"}</span></td><td>${d.reason}</td></tr>`).join("")}</tbody>
      </table>`;
  }
  refreshPlaylist();
}

document.getElementById("btnGenPlaylistQuick").onclick = () => runPlaylistGen(true);
document.getElementById("btnGenPlaylistFull").onclick = () => runPlaylistGen(true);
document.getElementById("btnScanMedia").onclick = async () => {
  const dir = document.getElementById("scanDirInput")?.value.trim() || "data/media";
  const r = await apiPost("/media/scan", { dir });
  showToast(`Escaneo completado: ${r.imported || 0} archivos`);
  refreshQuickGenres();
  loadSecondaryView("biblioteca");
};
document.getElementById("audioUploadInput").onchange = async (e) => {
  const files = Array.from(e.target.files || []);
  if (!files.length) return;
  let okCount = 0;
  try {
    for (const file of files) {
      const buf = await file.arrayBuffer();
      const bytes = new Uint8Array(buf);
      let bin = "";
      const chunk = 0x8000;
      for (let i = 0; i < bytes.length; i += chunk) {
        bin += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
      }
      const r = await apiPost("/media/upload", {
        filename: file.name,
        data_base64: btoa(bin)
      });
      if (r.ok) okCount++;
      else showToast(r.error || `Error al subir ${file.name}`);
    }
    showToast(`Subidos ${okCount} de ${files.length} archivos reales`);
    refreshQuickGenres();
    loadSecondaryView("biblioteca");
  } finally {
    e.target.value = "";
  }
};
document.getElementById("btnVerifyMedia").onclick = async () => {
  const r = await apiPost("/media/verify");
  if (r.ok) showToast(`Verificación completada: ${r.missing ?? 0} archivos faltantes`);
  else showToast(r.error || "Error al verificar archivos");
  loadSecondaryView("biblioteca");
};
document.getElementById("mediaSearchInput").oninput = () => loadSecondaryView("biblioteca");

// Keyboard shortcuts F1-F12 for Cartuchera
window.addEventListener("keydown", (e) => {
  if (e.key.startsWith("F") && e.key.length <= 3) {
    const pad = state.cart.find(p => p.shortcut === e.key);
    if (pad) {
      e.preventDefault();
      window.triggerPad(pad.id);
    }
  }
});

async function refreshAllData() {
  const setup = await apiGet("/station/setup");
  if (setup && setup.setup_completed === false) {
    openSetupModal();
  }
  await Promise.all([
    refreshStations(),
    refreshPlaylist(),
    refreshCart(),
    refreshSources(),
    refreshClocksAndSchedule(),
    refreshRotation(),
    refreshQuickGenres()
  ]);
}

async function refreshQuickGenres() {
  const media = await apiGet("/media");
  const sel = document.getElementById("pmGenreQuick");
  if (!sel) return;
  const genres = Array.from(new Set((media || []).map(m => m.genre).filter(Boolean)));
  const opts = ["Todos", ...genres.filter(g => g !== "Todos")];
  sel.innerHTML = opts.map(g => `<option value="${g}">${g}</option>`).join("");
}

refreshAllData().then(connectWebSocket);
