// SPDX-License-Identifier: GPL-3.0-only
"use strict";
const $ = (id) => document.getElementById(id);
const pct = (n) => (n == null ? "—" : (n > 0 ? "+" : "") + n / 10 + "%");
let current,
  previousLog,
  polling = false;
function status(id, text, type = "") {
  $(id).textContent = text;
  $(id).className = "status " + type;
}
function error(message) {
  $("error").textContent = message;
  $("error").hidden = !message;
}
function draw(history, speeds) {
  const canvas = $("plot");
  const w = canvas.clientWidth,
    h = canvas.clientHeight,
    ratio = devicePixelRatio;
  canvas.width = w * ratio;
  canvas.height = h * ratio;
  const c = canvas.getContext("2d");
  c.scale(ratio, ratio);
  const x = (age) => w - 15 - (age * (w - 65)) / 30;
  const y = (demand) => 18 + ((1000 - demand) * (h - 54)) / 2000;
  function line(x1, y1, x2, y2, color) {
    c.beginPath();
    c.moveTo(x1, y1);
    c.lineTo(x2, y2);
    c.strokeStyle = color;
    c.stroke();
  }
  c.font = "12px monospace";
  c.fillStyle = "#adbcba";
  for (let age = 30; age >= 0; age -= w < 450 ? 10 : 5) {
    line(x(age), y(-1000), x(age), y(1000), "#344043");
    c.textAlign = "center";
    c.fillText(age ? "−" + age + "s" : "Now", x(age), h - 12);
  }
  for (const demand of [-1000, -500, 0, 500, 1000]) {
    line(x(30), y(demand), x(0), y(demand), demand ? "#384446" : "#637070");
    c.textAlign = "right";
    c.fillText(pct(demand), x(30) - 8, y(demand) + 4);
  }
  if (!history.length) {
    c.textAlign = "center";
    c.fillText("Waiting for telemetry", x(15), y(0) - 14);
  }
  c.lineWidth = 2.5;
  let prior;
  for (const [age, demand, boot] of history) {
    if (prior && prior[0] - age < 1.1 && prior[2] === boot) {
      line(x(prior[0]), y(prior[1]), x(age), y(prior[1]), "#ff9a4a");
      line(x(age), y(prior[1]), x(age), y(demand), "#ff9a4a");
    }
    c.beginPath();
    c.arc(x(age), y(demand), age < 0.6 ? 4 : 1.8, 0, 2 * Math.PI);
    c.fillStyle = "#ffad6b";
    c.fill();
    prior = [age, demand, boot];
  }
  if (speeds) {
    c.lineWidth = 2;
    for (let i = 1; i < speeds.length; i++) {
      const [a, v] = speeds[i - 1], [b, u] = speeds[i];
      if (a - b < .6) line(x(a), y(v), x(b), y(u), "#65e2cf");
    }
  }
}
const radioHints = {
  off: "Radio interrupted. Only Local stop can reach the decoder.",
  commands: "All throttle commands, including Emergency stop, are lost. Use Local stop.",
  replies: "Commands can take effect without acknowledgement. Check local demand.",
  telemetry: "Reports are lost. Commands and replies still pass.",
};
function diagnostics(s) {
  $("restartTools").hidden = !s.simulated;
  for (const key of ["decoder", "cab"]) {
    const stats = s.diagnostics?.[key] ?? {};
    const rows = [
      ["Last boot", stats.cause],
      ["Console", stats.storageError ? "Storage failure" : s[key] ? "Online" : "Offline"],
      ["Frames generated", stats.tx],
      ["Frames processed", stats.rx],
    ];
    if (s.simulated) rows.push(["Simulated drops", stats.dropped]);
    if (key === "decoder") rows.push(
      ["Watchdog stops", stats.watchdog], ["Rejected commands", stats.rejected]
    );
    $(key + "Stats").replaceChildren(...rows.flatMap(([name, value]) => {
      const term = document.createElement("dt"), item = document.createElement("dd");
      term.textContent = name;
      item.textContent = value ?? "—";
      if (value === "Storage failure") item.className = "failure";
      return [term, item];
    }));
  }
}
const outputs = ["Headlight", "Bell", "Whistle", "Cab light", "Smoke",
  "Engine sound", "Accessory 1", "Accessory 2"];
const functionButtons = outputs.map((label, slot) => {
  const button = document.createElement("button");
  button.type = "button";
  button.onclick = () => {
    const mask = current.sample?.functions;
    if (mask == null) return;
    const on = (current.profile?.[slot].pulse ?? (slot === 2)) || !(mask & (1 << slot));
    send("cab", "fn " + slot + " " + Number(on));
  };
  $("functions").append(button);
  return button;
});
// One encoder gesture produces at most one revision-bound command. Never
// replay a gesture after a lost reply, a new owner or a new simulator boot.
let portable = false, reverse = false, drag, pendingTurn;
let dialHelp = "Drag up or down, then release · 2.5% per step";
function dialAngle(magnitude) {
  $("pointer").style.setProperty("--angle", (magnitude * .28 - 140) + "deg");
}
function cancelGesture() {
  drag = undefined;
  $("dialNote").textContent = dialHelp;
}
function navigateMenu(key, delta = 0) {
  if (!portable || !current.menu) return;
  cancelGesture();
  send("cab", ["menu", current.panelRevision, current.menu.revision, key, delta].join(" "));
}
$("menuBack").onclick = () => navigateMenu("back");
$("menuSelect").onclick = () => navigateMenu("select");
$("menuClose").onclick = () => navigateMenu("close");

function moving(s) {
  return s.consist ? s.consist.members.some(u => u.speed) : !!s.decoder?.speed;
}
function opposite(s, direction) {
  const units = s.consist?.members ?? [s.decoder];
  return units.some(u => u?.speed && (u.speed < 0) !== (direction !== !!u.reversed));
}
function trainPanel(s) {
  const g = s.consist;
  $("train").hidden = !g;
  $("telemetryTitle").textContent = g ? "Consist · Lead telemetry" : "Decoder telemetry";
  $("offer").textContent = g ? "1. Offer all" : "1. Offer control";
  $("claim").textContent = g ? "2. Claim all" : "2. Claim";
  $("localStop").textContent = g ? "Local stop all" : "Local stop";
  $("linkLabel").textContent = g ? "Lead radio" : "Simulated radio";
  if (!g) return;
  $("trainName").textContent = g.name;
  $("trainLimit").textContent = "Limit " + g.limit / 10 + "%";
  $("trainWarning").classList.toggle("alarm", s.fleet.blocked);
  $("trainWarning").textContent = s.fleet.blocked && moving(s) ?
    "Stop incomplete · Unit still moving. Use Local stop all now." : s.fleet.blocked ?
    "Group stop requested. Check every unit, restore radio and use Local stop all." :
    "Local simulation · Demand / speed · Functions on lead only";
  g.members.forEach((u, i) => {
    let row = $("unit" + i);
    if (!row) {
      row = document.createElement("div");
      row.className = "unit";
      row.id = "unit" + i;
      const mode = $("link").cloneNode(true);
      mode.id = "unitRadio" + i;
      mode.onchange = () => send("link", i + " " + mode.value);
      row.append(document.createElement("strong"), document.createElement("span"), mode,
                 document.createElement("small"));
      $("units").append(row);
    }
    const [name, readout, mode, detail] = row.children;
    row.classList.toggle("movingFault", !!s.fleet.blocked && !!u.speed);
    name.textContent = (i ? "" : "Lead · ") + u.name;
    readout.textContent = pct(u.demand) + " / " + pct(u.speed);
    mode.setAttribute("aria-label", u.name + " radio");
    mode.disabled = !s.decoder;
    if (mode.value !== u.link) mode.value = u.link;
    detail.textContent = (u.reversed ? "Reversed" : "Forward") + " · Trim " +
      (u.trim > 0 ? "+" : "") + u.trim + "% · " + (u.inhibited ? "Inhibited" : "Active") +
      (u.fresh ? "" : " · No telemetry");
  });
}

function menuScreen(s, active) {
  const display = $("menuDisplay");
  const {page, cursor, step} = s.menu;
  const titles = ["Locomotive", "Functions", "Device status", "Speed step"];
  if (s.consist) titles[0] = "Consist";
  const rows = [];
  function row(label, value = "", highlight = false) {
    const line = document.createElement("div");
    line.className = highlight ? "readout selected" : "readout";
    for (const text of [label, value]) {
      const span = document.createElement("span");
      span.textContent = text;
      line.append(span);
    }
    rows.push(line);
  }
  const counter = page === 4 ? (cursor + 1) + "/2" : page === 3 ? (cursor < 4 ? "1/2" : "2/2") : "";
  row(page === 1 ? "MENU" : titles[page - 2].toUpperCase(), counter);
  if (page === 1) {
    titles.forEach((title, i) => row(title, "›", cursor === i));
  } else if (page === 2 && s.consist) {
    row(s.consist.name, s.fleet.blocked ? "Local stop all" :
      active ? (s.cab.demand ? "Zero first" : moving(s) ? "Braking" : "Release all") :
      s.fleet.unavailable ? "Unavailable" : s.cab?.offer ? "Claim all" : "Await offer", true);
    row("Powered units", s.consist.members.length);
  } else if (page === 2 && s.fleet) {
    const {slot, count, blocked} = s.fleet;
    const action = blocked ? "Use local stop" :
      active ? (s.cab.demand ? "Zero first" : s.decoder.speed ? "Braking" : "Release") :
      s.fleet.unavailable ? "Unavailable" : s.cab?.offer ? "Claim" : s.decoder?.inhibited ? "Selected" : "Stop first";
    const other = blocked || active || s.cab?.offer || !s.decoder?.inhibited ? "Locked" : "Choose";
    for (let i = 0; i < count; ++i)
      row(s.fleet.names?.[i] ?? "Loco " + (i + 1), i === slot ? action : other, i === cursor);
  } else if (page === 2) {
    row("Paired decoder", active ? "Yours" : s.cab?.offer && s.control?.offered !== "web" ? "Select to claim" : "Await offer", true);
  } else if (page === 3) {
    const first = cursor < 4 ? 0 : 4;
    for (let i = first; i < first + 4; ++i) {
      const slot = s.profile?.[i], mask = s.sample?.functions;
      row("F" + i + " " + (slot?.label ?? outputs[i]),
          slot?.enabled === false ? "Disabled" : mask == null ? "—" : mask & (1 << i) ? "ON" : "OFF", cursor === i);
    }
  } else if (page === 4) {
    if (!cursor) {
      row("Radio", s.link ?? "—");
      row("Telemetry", s.sample ? s.age + " ms" : "Unknown");
      row("Boot", s.sample?.boot ?? "—");
      row("Sequence", s.sample?.seq ?? "—");
    } else {
      const stats = s.diagnostics?.decoder;
      row("Watchdog stops", stats?.watchdog ?? "—");
      row("Rejected commands", stats?.rejected ?? "—");
    }
  } else {
    [25, 50, 100].forEach((n, i) => row(n / 10 + "%", step === n ? "Set" : "", cursor === i));
  }
  row($("lcdMode").textContent, ((s.fleet?.performance ?? s.performance) ? "SIM " : "DEC ") + $("lcdActual").textContent);
  display.replaceChildren(...rows);
}
function panel(s, active) {
  const c = s.cab, version = s.panelRevision;
  if (s.menu?.page) portable = true;
  $("switchPanel").hidden = !s.simulated;
  $("switchPanel").textContent = portable ? "Slider" : "Handheld";
  $("cabPanel").classList.toggle("portable", portable);
  $("sliderControls").hidden = portable;
  $("handset").hidden = !portable;
  $("cabTitle").textContent = (portable ? "Handheld" : "Throttle") +
    (s.consist ? " · Group" : s.fleet ? " · Loco " + (s.fleet.slot + 1) : "");
  const perf = s.fleet?.performance ?? s.performance;
  $("rosterInfo").hidden = !perf;
  if (perf) {
    $("rosterSync").textContent = s.fleet?.unavailable ? "Claims paused · " + s.fleet.sync : s.fleet?.sync ?? "";
    $("rosterName").textContent = s.fleet ? [s.fleet.names[s.fleet.slot], s.fleet.model].filter(Boolean).join(" · ") : "Applied decoder settings";
    $("rosterPerf").textContent = (s.consist ? "Lead · Max " : "Max ") + perf.maximum + "% · Accel " +
      perf.acceleration + "%/s · Brake " + perf.braking + "%/s · Momentum " + (perf.momentum ? "on" : "off") + ((s.fleet?.calibration ?? s.calibration) ? " · Calibrated" : "");
  }
  const browsing = !!s.menu?.page;
  $("switchPanel").disabled = browsing;
  if (!portable) return;
  $("menuBack").textContent = browsing ? "Back" : "Menu";
  $("menuClose").disabled = !browsing;
  $("menuBack").disabled = $("menuSelect").disabled = !s.menu;
  $("driveDisplay").hidden = browsing;
  $("menuDisplay").hidden = !browsing;
  dialHelp = browsing ? "Turn to scroll · Press to select" :
    "Drag up or down, then release · " + (s.menu?.step ?? 25) / 10 + "% per step";
  if (!drag) $("dialNote").textContent = dialHelp;
  if (version !== pendingTurn) pendingTurn = undefined;
  if ((!active && !browsing) || (drag && (drag.version !== version || drag.screen !== s.menu?.revision))) cancelGesture();
  if (!active) { reverse = false; pendingTurn = undefined; }
  else if (c.demand && pendingTurn == null) reverse = c.demand < 0;
  const confirmed = c?.state === "accepted" && s.decoder && !s.decoder.inhibited;
  const magnitude = confirmed ? Math.abs(c.demand) : 0;
  $("lcdDemand").textContent = confirmed ? pct(c.demand) : "—";
  $("lcdSource").textContent = s.consist ? "LEAD SPEED" : perf ? "SIM SPEED" : "DECODER";
  $("lcdActual").textContent = pct(perf ? s.decoder?.speed : s.sample?.demand);
  $("lcdMode").textContent = s.decoder?.trip ? "TRIPPED" : s.control?.owner === "web" ?
    "WEB OWNER" : c?.offer ? "OFFER" : s.decoder?.inhibited && c?.state === "accepted" ? "INHIBITED" : (c?.state ?? "offline").toUpperCase();
  $("lcdDir").textContent = reverse ? "REV" : "FWD";
  $("lcdBar").style.setProperty("--level", magnitude / 10 + "%");
  if (!drag) dialAngle(magnitude);
  for (const id of ["forward","reverse","less","more","dialZero","dialKeep","knob"])
    $(id).disabled = !active || version == null || pendingTurn != null;
  if (perf && active && !c.demand && opposite(s, reverse)) {
    $("more").disabled = $("knob").disabled = true;
  }
  if (browsing) {
    menuScreen(s, active);
    $("forward").disabled = $("reverse").disabled = true;
    $("less").disabled = $("more").disabled = $("knob").disabled = false;
  }
  $("knob").setAttribute("aria-label", browsing ? "Menu dial" : "Speed dial");
  $("less").setAttribute("aria-label", browsing ? "Previous item" : "Decrease speed");
  $("more").setAttribute("aria-label", browsing ? "Next item" : "Increase speed");
  $("forward").setAttribute("aria-pressed", String(!reverse));
  $("reverse").setAttribute("aria-pressed", String(reverse));
  $("dialStop").disabled = !c;
}
function turn(steps, direction = reverse) {
  if ($("knob").disabled || !portable) return;
  if (current.menu?.page) return navigateMenu("scroll", steps);
  const version = current.panelRevision;
  cancelGesture();
  reverse = direction;
  pendingTurn = version;
  panel(current, true);
  send("cab", "turn " + version + (direction ? " R " : " F ") + steps).then(ok => {
    if (!ok && pendingTurn === version) {
      pendingTurn = undefined;
      render(current);
    }
  });
}
$("switchPanel").onclick = () => {
  portable = !portable;
  cancelGesture();
  setTarget(0);
  render(current);
};
$("forward").onclick = () => turn(0, false);
$("reverse").onclick = () => turn(0, true);
$("less").onclick = () => turn(-1);
$("more").onclick = () => turn(1);
$("dialZero").onclick = () => current.menu?.page ? send("cab", "drive 0") : turn(-40);
$("knob").onclick = e => { if (!e.detail) navigateMenu("select"); };
$("knob").onkeydown = e => {
  if (e.key === "Escape") return navigateMenu("back");
  if (e.key === "Home") { e.preventDefault(); $("dialZero").click(); return; }
  if (["ArrowUp","ArrowRight","ArrowDown","ArrowLeft"].includes(e.key)) {
    e.preventDefault();
    if (!e.repeat) turn([current.menu?.page ? "ArrowDown" : "ArrowUp","ArrowRight"].includes(e.key) ? 1 : -1);
  }
};
$("knob").onpointerdown = e => {
  if (!e.isPrimary || e.button !== 0 || $("knob").disabled) return;
  $("knob").setPointerCapture(e.pointerId);
  drag = { id:e.pointerId, y:e.clientY, start:Math.abs(current.cab?.demand ?? 0),
           version:current.panelRevision, screen:current.menu?.revision, steps:0 };
};
$("knob").onpointermove = e => {
  if (drag?.id !== e.pointerId) return;
  drag.steps = Math.max(-40, Math.min(40, Math.trunc((drag.y - e.clientY) / (current.menu?.page ? 18 : 6))));
  if (current.menu?.page) {
    $("dialNote").textContent = "Scroll " + drag.steps + " · Release to apply";
    return;
  }
  const target = Math.max(0, Math.min(current.consist?.limit ?? (current.fleet?.performance?.maximum ?? current.performance?.maximum ?? 100) * 10, drag.start + drag.steps * (current.menu?.step ?? 25)));
  dialAngle(target);
  $("dialNote").textContent = "Release to request " + pct(reverse ? -target : target);
};
$("knob").onpointerup = e => {
  if (drag?.id !== e.pointerId) return;
  const steps = drag.steps, dragDistance = drag.y - e.clientY;
  cancelGesture();
  if (steps) turn(steps);
  else if (Math.abs(dragDistance) < 5) navigateMenu("select");
};
$("knob").onlostpointercapture = $("knob").onpointercancel = cancelGesture;
window.addEventListener("blur", cancelGesture);

function render(s) {
  commissioning(s);
  diagnostics(s);
  const { decoder: d, cab: c, sample: t } = s;
  const accepted = c?.state === "accepted";
  const gate = s.control;
  const active = (!gate || gate.owner === "handheld") && accepted && !d?.trip && !d?.inhibited && !!d;
  if (!active && current?.cab?.state === "accepted") setTarget(0);
  if (s.fleet && s.fleet.generation !== current?.fleet?.generation) {
    cancelGesture();
    pendingTurn = undefined;
    reverse = false;
    setTarget(0);
  }
  const max = s.consist ? s.consist.limit / 10 : s.fleet?.performance?.maximum ?? s.performance?.maximum ?? 100;
  $("range").step = s.consist ? "0.1" : "1";
  $("range").min = -max;
  $("range").max = max;
  current = s;
  panel(s,active);
  trainPanel(s);
  $("clock").textContent = new Date().toTimeString().slice(0, 8);
  $("mode").textContent = s.simulated
    ? "Host simulation"
    : "USB · Wireless boards";
  $("hint").textContent =
    s.diagnostics?.decoder.storageError || s.diagnostics?.cab.storageError
      ? s.simulated ? "Storage failure. Restart the simulator to recover." : "Storage failure. Inspect device storage before restarting."
      : s.fleet?.blocked
      ? s.consist && moving(s) ? "Stop incomplete. A unit is still moving. Use Local stop all now." : s.consist ? "Consist locked. Check all units and use Local stop all." : "Release unconfirmed. Use Local stop on this decoder before switching."
      : active && !c.demand && moving(s)
      ? "Braking. Wait for simulated standstill before reversing or releasing control."
      : !d || !c
      ? "Waiting for the decoder and throttle consoles."
      : d.trip
        ? "Decoder fault active. Clear it before offering control again."
        : radioHints[s.link]
          ? radioHints[s.link]
          : c.offer
            ? "Offer received. Claim control before the decoder window closes."
            : c.state === "uncertain"
              ? "Waiting for a reply. Stop can interrupt a pending command."
              : d.inhibited
                ? "Start by offering control from the decoder, then claim it on the throttle."
                : !accepted
                  ? "No confirmed session. Use Local stop before offering control again."
                  : "Control granted. Apply a target or send a manual keepalive.";
  $("demand").textContent = pct(t?.demand);
  $("motion").textContent = t
    ? ["Unknown", "Stationary", "Moving"][t.motion]
    : "Unknown";
  $("age").textContent = t ? s.age + " ms" : "—";
  for (const key of ["boot", "session", "seq"])
    $(key).textContent = t?.[key] ?? "—";
  status(
    "verified",
    t
      ? t.trip
        ? "Verified · Trip"
        : "Verified"
      : s.history.length
        ? "Stale · Unknown"
        : "Awaiting offer",
    t ? (t.trip ? "bad" : "good") : "warn",
  );
  status(
    "local",
    !d ? "Offline" : d.trip ? "Tripped" : d.inhibited ? "Inhibited" : "Active",
    d?.trip ? "bad" : d && !d.inhibited ? "good" : "",
  );
  status(
    "cabState",
    c?.offer
      ? "Offer received"
      : c
        ? c.state[0].toUpperCase() + c.state.slice(1)
        : "Offline",
    accepted ? "good" : c?.state === "uncertain" ? "warn" : "",
  );
  $("ack").textContent = accepted ? pct(c.demand) : "—";
  $("direct").textContent = pct(d?.demand);
  $("offer").disabled = s.fleet?.unavailable || s.fleet?.blocked || !d?.inhibited || d.trip || c?.offer;
  $("claim").disabled = s.fleet?.unavailable || !c?.offer || d?.trip || (!!gate && gate.offered !== "handheld");
  $("transfer").hidden = !gate;
  if (gate) {
    const web = gate.owner === "web";
    $("peers").textContent = gate.decoderId ? gate.decoderId + " · Handheld " + gate.handheldId + " · Gateway " + gate.gatewayId : "";
    const pending = gate.requesterLabel;
    $("requestCab").hidden = !web || !!pending || !accepted;
    $("cancelCab").hidden = pending !== "Handheld";
    $("approveCab").hidden = $("declineCab").hidden = !active || !pending;
    $("approveCab").disabled = !!c.demand || moving(s);
    $("handoff").hidden = !!pending;
    $("ownership").textContent = pending ? pending + " requested control · Stop to approve" :
      gate.reservedLabel ? "Claim reserved for " + gate.reservedLabel :
      web ? gate.actorLabel + " controls this decoder" :
      gate.offered === "web" ? "Waiting for the browser to claim" :
      gate.owner === "handheld" ? "Handheld control · Apply zero before passing" :
      gate.offered === "handheld" ? "Handheld may claim" : "No owner";
    $("webOffer").disabled = !d?.inhibited || d.trip || gate.offered !== "none";
    $("handoff").disabled = !active || c.demand !== 0 || moving(s);
    if (web || gate.offered === "web") $("hint").textContent = $("ownership").textContent;
    if (gate.handheldRevoked) {
      $("offer").disabled = $("claim").disabled = true;
      $("requestCab").hidden = true;
      $("peers").textContent += " · Handheld access revoked";
      $("hint").textContent = "Handheld revoked. Use Offer to browser for web control. Local stop remains available.";
    }
  }
  const mask = t?.functions;
  functionButtons.forEach((button, slot) => {
    const on = !!(mask & (1 << slot));
    const setting = s.profile?.[slot];
    button.hidden = setting?.enabled === false;
    button.disabled = button.hidden || !active || mask == null;
    button.title = (setting?.pulse ?? (slot === 2)) ? (setting?.pulseMs ?? 1000) + " ms pulse" : "Toggle";
    button.setAttribute("aria-pressed", mask == null ? "mixed" : String(on));
    const channel = setting?.output ?? slot + 1;
    const channels = setting?.partner ? [channel, setting.partner] : [channel];
    const levels = channels.map(n => "OUT " + n + (t?.levels ? " " + t.levels[n - 1] + "%" : ""));
    const effect = setting?.behavior ?? "steady";
    button.title += " · " + effect + " · " + (setting?.brightness ?? 100) + "%";
    if (portable) {
      button.textContent = "F" + slot + " · " + (setting?.label ?? outputs[slot]) + (mask == null ? " ?" : "");
      return;
    }
    button.textContent = (setting?.label ?? outputs[slot]) + " · " +
      (mask == null ? "—" : on ? "On" : "Off") + " · " + levels.join(" / ");
  });
  $("functionNote").textContent = mask == null ? "Function state unknown" :
    s.profile ? "Reported by decoder · Locomotive profile" : "Reported by decoder · Whistle pulses for 1 s";
  $("keep").disabled = !active;
  $("apply").disabled = !active || unsafeReverse(s);
  $("localStop").disabled = $("trip").disabled = !d;
  $("stop").disabled = !c;
  $("trip").textContent = d?.trip ? "Clear fault" : "Trip fault";
  $("link").disabled = !d || !c;
  $("radio").hidden = !s.simulated;
  if ($("link").value !== s.link) $("link").value = s.link;
  $("speedLegend").hidden = !s.speeds;
  $("simSpeed").textContent = pct(d?.speed);
  draw(s.history, s.speeds);
  const signature = JSON.stringify(s.events);
  if (signature !== previousLog) {
    previousLog = signature;
    $("log").replaceChildren(
      ...s.events.map(([time, source, text]) => {
        const row = document.createElement("div");
        row.className = "entry";
        const stamp = document.createElement("span"),
          label = document.createElement("b");
        stamp.textContent = time;
        label.textContent = source;
        label.dataset.source = source;
        row.append(stamp, label, document.createTextNode(text));
        return row;
      }),
    );
  }
}
async function poll() {
  if (polling) return;
  polling = true;
  try {
    const r = await fetch("/state", { signal: AbortSignal.timeout(1200) });
    if (!r.ok) throw Error();
    render(await r.json());
    if ($("error").textContent.startsWith("Disconnected")) error("");
  } catch {
    render({ simulated: current?.simulated, events: [], history: [] });
    error("Disconnected from the bench. Device state is unknown.");
  } finally {
    polling = false;
  }
}
async function send(target, command) {
  error("");
  try {
    const r = await fetch("/command", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ target, command, profileId: current?.control?.profileId, revision: current?.control?.revision, generation: current?.fleet?.generation }),
      signal: AbortSignal.timeout(1500),
    });
    if (!r.ok) throw Error();
    await poll();
    return true;
  } catch {
    error("Command unconfirmed. Check the decoder console.");
    return false;
  }
}
function setTarget(number) {
  $("range").value = number;
  $("target").textContent = pct(Math.round(number * 10));
  $("apply").textContent = "Apply " + pct(Math.round(number * 10));
}
document.querySelectorAll("[data-send]").forEach(
  (b) =>
    (b.onclick = () => {
      if (["stop", "dialStop", "localStop"].includes(b.id)) {
        cancelGesture();
        setTarget(0);
      }
      send(...b.dataset.send.split(" "));
    }),
);
function unsafeReverse(s) {
  if (!s.fleet?.performance && !s.performance) return false;
  const target = Number($("range").value);
  return target * s.cab?.demand < 0 || (target !== 0 && opposite(s, target < 0));
}
$("range").oninput = (e) => { setTarget(e.target.value); render(current); };
$("neutral").onclick = () => { setTarget(0); render(current); };
$("apply").onclick = () =>
  send("cab", "drive " + Math.round(Number($("range").value) * 10));
$("trip").onclick = () =>
  send("decoder", current.decoder.trip ? "clear" : "trip");
$("link").onchange = (e) => send("link", e.target.value);
$("export").onclick = () => {
  const a = document.createElement("a");
  const blob = new Blob(
    [JSON.stringify({ captured: new Date(), ...current }, null, 2)],
    { type: "application/json" },
  );
  a.href = URL.createObjectURL(blob);
  a.download = "railruntime-trace.json";
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};
poll();
setInterval(poll, 250);

// Results describe one immutable roster snapshot, independent of the live cab.
let checkRevision, checkReport, checkRequest = 0;
function resetChecks() {
  ++checkRequest;
  checkReport = null;
  $("checkSave").hidden = true;
  $("checkRun").disabled = false;
  $("checkStatus").textContent = "";
  $("checkResults").replaceChildren();
}
function commissioning(s) {
  const revision = s.commissioning ? JSON.stringify([s.fleet?.generation, s.fleet?.names, s.fleet?.count]) : null;
  if (revision === checkRevision) return;
  checkRevision = revision;
  resetChecks();
  $("commission").hidden = !revision;
  if (!revision) return;
  const names = s.fleet?.names ?? Array.from({length: s.fleet?.count ?? 1}, (_, i) => "Loco " + (i + 1));
  $("checkLoco").replaceChildren(...names.map((name, i) => new Option(name, i)));
  $("checkLoco").selectedIndex = s.fleet?.slot ?? 0;
}
$("checkLoco").onchange = resetChecks;
$("checkRun").onclick = async () => {
  resetChecks();
  const request = checkRequest;
  $("checkRun").disabled = true;
  $("checkStatus").textContent = "Running isolated checks…";
  try {
    const response = await fetch("/commission", {
      method: "POST", headers: {"Content-Type": "application/json"},
      body: JSON.stringify({slot: Number($("checkLoco").value), generation: current.fleet?.generation}),
    });
    if (!response.ok) throw new Error();
    const report = await response.json();
    if (request !== checkRequest) return;
    checkReport = report;
    const failed = report.checks.filter(c => !c.passed);
    $("checkStatus").textContent = failed.length ? failed.length + " failed · Review before continuing" :
      report.checks.length + " simulated checks passed";
    const groups = new Map();
    for (const check of report.checks) {
      if (!groups.has(check.stage)) groups.set(check.stage, []);
      groups.get(check.stage).push(check);
    }
    for (const [stage, rows] of groups) {
      const panel = document.createElement("details");
      const heading = document.createElement("summary");
      const ok = rows.every(c => c.passed);
      heading.textContent = stage + " · " + (ok ? "Passed" : "Failed");
      panel.open = !ok;
      panel.append(heading);
      for (const row of rows) {
        const line = document.createElement("div");
        line.className = row.passed ? "checkPass" : "checkFail";
        line.textContent = (row.passed ? "✓ " : "Failed · ") + row.detail;
        panel.append(line);
      }
      $("checkResults").append(panel);
    }
    $("checkSave").hidden = false;
  } catch {
    if (request === checkRequest) $("checkStatus").textContent = "Checks unavailable. Verify the roster and retry.";
  } finally {
    if (request === checkRequest) $("checkRun").disabled = false;
  }
};
$("checkSave").onclick = () => {
  const file = new Blob([JSON.stringify(checkReport, null, 2)], {type: "application/json"});
  const link = document.createElement("a");
  link.href = URL.createObjectURL(file);
  link.download = "commissioning-slot-" + (checkReport.slot + 1) + ".json";
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
};
