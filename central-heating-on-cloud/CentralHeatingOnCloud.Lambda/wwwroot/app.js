// Talks to the two app-facing endpoints on this same API - see Routes.cs
// (MapLatestStatus/MapSetDesiredState) and QUACK.md for the field names
// below (hotwater, boot-id, fulfilled-state-id, received_at,
// zone-boost-1..5). /desired-state is one endpoint for the whole desired
// state - a request sets either DesiredState (hot water) or Zone/Cancel
// (a zone boost), never both.
//
// The API key is entered on first use and kept in this device's
// localStorage (see API_KEY_STORAGE_KEY below) - never hardcoded here, so
// there's nothing sensitive in this file itself.

const API_KEY_STORAGE_KEY = "centralheating.apiKey";
const POLL_INTERVAL_MS = 15000;
const ZONE_KEYS = ["z1", "z2", "z3", "z4", "z5"];
const ACTUATOR_KEYS = ["o1", "o2", "o3", "o4", "o5", "o6", "hw", "boiler"];

// Zone numbering is the wire protocol (QUACK.md); these names are
// display-only, per ProcessHeating()'s actual zone->output wiring
// (Common/CentralHeating.c): z1 drives o1+o2 (entrance+living room are on
// one zone input), z2->o3, z3->o4, z4->o5. Zone 5 (->o6) has no room wired
// to it yet, so it's left out of this list entirely - the UI only ever
// offers as many boost rows as this array has entries.
const ZONE_ROOM_NAMES = ["Entrance + Living room", "Kids bedrooms", "Master bedroom", "Study"];

// How long a "confirmed" message stays on screen before it clears itself,
// per action. These deliberately mirror the real durations the firmware/
// Lambda apply server-side - see StartHotWater() (fixed 3600s) and
// ReadTemperatureData/ReportStatusAndProcessDesiredState's zone-boost
// handling in Common/CentralHeating.c, and ZoneBoostMinutes in Routes.cs.
// They are duplicated here only to decide how long a cosmetic message stays
// up, not to control any real behaviour, so drifting slightly out of sync
// with the firmware is harmless - "roughly" its own duration, not exact.
// Turning something off/cancelling has no duration to track at all (it's
// instant), so those just get a brief acknowledgement instead.
const HOT_WATER_ON_DURATION_MS = 60 * 60 * 1000;
const ZONE_BOOST_DURATION_MS = 30 * 60 * 1000;
const INSTANT_CONFIRMATION_DISPLAY_MS = 60 * 1000;

// Upper bound (exclusive) for each band, checked in order.
const TEMPERATURE_BANDS = [
  { below: 30, className: "temp-cold" },
  { below: 40, className: "temp-lukewarm" },
  { below: 50, className: "temp-warm" },
  { below: Infinity, className: "temp-hot" },
];

function temperatureClass(value) {
  return TEMPERATURE_BANDS.find((band) => value < band.below).className;
}

const elKeySetup = document.getElementById("key-setup");
const elKeyInput = document.getElementById("key-input");
const elKeySave = document.getElementById("key-save");
const elKeyError = document.getElementById("key-error");
const elDashboard = document.getElementById("dashboard");
const elState = document.getElementById("state");
const elTemperature = document.getElementById("temperature");
const elLastCommand = document.getElementById("last-command");
const elLastHeard = document.getElementById("last-heard");
const elScreenZones = document.getElementById("screen-zones");
const elScreenActuators = document.getElementById("screen-actuators");
const elBoost = document.getElementById("boost");
const elCancel = document.getElementById("cancel");
const elZoneBoosts = document.getElementById("zone-boost-rows");
const elError = document.getElementById("error");
const elChangeKey = document.getElementById("change-key");

let latestStatus = null;
let pollTimer = null;

function getApiKey() {
  return localStorage.getItem(API_KEY_STORAGE_KEY);
}

function setApiKey(key) {
  localStorage.setItem(API_KEY_STORAGE_KEY, key);
}

function clearApiKey() {
  localStorage.removeItem(API_KEY_STORAGE_KEY);
}

// Pending/confirmed tracking is keyed per action ("hotwater", "zone-1" ..
// "zone-5") rather than one global slot, since every action now shares one
// desired-state-id space (QUACK.md) - a zone boost and a hot-water toggle
// can be in flight independently of each other.
function pendingStorageKey(action) {
  return `centralheating.pending.${action}`;
}

function lastConfirmedStorageKey(action) {
  return `centralheating.lastConfirmed.${action}`;
}

function loadPending(action) {
  const raw = localStorage.getItem(pendingStorageKey(action));
  return raw ? JSON.parse(raw) : null;
}

function savePending(action, pending) {
  if (pending) {
    localStorage.setItem(pendingStorageKey(action), JSON.stringify(pending));
  } else {
    localStorage.removeItem(pendingStorageKey(action));
  }
}

function loadLastConfirmed(action) {
  const raw = localStorage.getItem(lastConfirmedStorageKey(action));
  return raw ? JSON.parse(raw) : null;
}

function saveLastConfirmed(action, lastConfirmed) {
  localStorage.setItem(lastConfirmedStorageKey(action), JSON.stringify(lastConfirmed));
}

// A pending action is confirmed once fulfilled-state-id reaches (not just
// equals) its id: because every action shares one id space, a *later*
// write by a different action (e.g. a zone boost landing after a hot-water
// toggle) still proves this one was applied too, since the document it was
// folded into already carried it forward. Plain string >= is safe here
// because of the fixed-width zero-padded epoch prefix (see QUACK.md's
// desired-state-id definition) - same trick the Pico itself relies on.
function resolvePending(action) {
  let pending = loadPending(action);
  if (pending && latestStatus["fulfilled-state-id"] >= pending.id) {
    saveLastConfirmed(action, { ...pending, at: Date.now() });
    savePending(action, null);
    pending = null;
  }
  return pending;
}

function showKeySetup(message) {
  stopPolling();
  elDashboard.hidden = true;
  elKeySetup.hidden = false;
  elKeyError.textContent = message || "";
  elKeyInput.value = "";
  elKeyInput.focus();
}

function showDashboard() {
  elKeySetup.hidden = true;
  elDashboard.hidden = false;
  startPolling();
}

async function apiFetch(path, options = {}) {
  const response = await fetch(path, {
    ...options,
    headers: { ...(options.headers || {}), "x-api-key": getApiKey() },
  });
  if (response.status === 403) {
    clearApiKey();
    showKeySetup("That key was rejected - check it and try again.");
    throw new Error("invalid API key");
  }
  if (!response.ok) {
    throw new Error(`${path} -> ${response.status}`);
  }
  return response;
}

function formatAgo(isoOrEpochSeconds) {
  const then = typeof isoOrEpochSeconds === "string" ? new Date(isoOrEpochSeconds) : new Date(isoOrEpochSeconds * 1000);
  const seconds = Math.max(0, Math.round((Date.now() - then.getTime()) / 1000));
  if (seconds < 60) return `${seconds}s ago`;
  if (seconds < 3600) return `${Math.round(seconds / 60)}m ago`;
  return `${Math.round(seconds / 3600)}h ago`;
}

function renderCell(key) {
  const on = latestStatus[key] === "on";
  const span = document.createElement("span");
  span.className = "cell" + (on ? " on" : "");
  span.textContent = key.toUpperCase();
  return span;
}

function renderScreen() {
  elScreenZones.replaceChildren(...ZONE_KEYS.map(renderCell));
  elScreenActuators.replaceChildren(...ACTUATOR_KEYS.map(renderCell));
}

// The heartbeat has no read-back for zone-boost state (it's inbound-only,
// hub -> Pico - see QUACK.md), so each row can only ever reflect what this
// device itself last requested, not ground truth: a status word while a
// request is unconfirmed, then a "confirmed" message that clears itself
// after roughly the boost's own duration (see ZONE_BOOST_DURATION_MS /
// INSTANT_CONFIRMATION_DISPLAY_MS above) - no attempt at an exact countdown
// this page can't actually verify.
function renderZoneBoosts() {
  const rows = ZONE_ROOM_NAMES.map((roomName, index) => {
    const zoneNumber = index + 1;
    const action = `zone-${zoneNumber}`;
    const pending = resolvePending(action);
    const lastConfirmed = loadLastConfirmed(action);
    const stillFresh = lastConfirmed && Date.now() - lastConfirmed.at < lastConfirmed.displayForMs;

    const row = document.createElement("div");
    row.className = "zone-row";

    const label = document.createElement("span");
    label.className = "zone-label";
    label.textContent = roomName;
    row.appendChild(label);

    const status = document.createElement("span");
    status.className = "zone-status";
    if (pending) {
      status.textContent = pending.cancel ? "Cancelling…" : "Boosting…";
    } else if (stillFresh) {
      status.textContent = `${lastConfirmed.cancel ? "Cancelled" : "Boosted"}, confirmed ${formatAgo(lastConfirmed.at / 1000)}`;
    } else {
      status.textContent = "";
    }
    row.appendChild(status);

    const boostButton = document.createElement("button");
    boostButton.className = "zone-button";
    boostButton.textContent = "Boost";
    boostButton.addEventListener("click", () => setZoneBoost(zoneNumber, false));
    row.appendChild(boostButton);

    const cancelButton = document.createElement("button");
    cancelButton.className = "zone-button";
    cancelButton.textContent = "Cancel";
    cancelButton.addEventListener("click", () => setZoneBoost(zoneNumber, true));
    row.appendChild(cancelButton);

    return row;
  });

  elZoneBoosts.replaceChildren(...rows);
}

function render() {
  if (!latestStatus) {
    elState.textContent = "…";
    elTemperature.textContent = "";
    elLastHeard.textContent = "";
    return;
  }

  const pending = resolvePending("hotwater");
  const hotwaterOn = latestStatus["hotwater"] === "on";

  if (pending) {
    const waitedSeconds = Math.round((Date.now() - pending.since) / 1000);
    elState.textContent = waitedSeconds < 60 ? `Turning ${pending.desiredState}…` : `Requested ${pending.desiredState} ${formatAgo(pending.since / 1000)}, house hasn't confirmed yet`;
  } else {
    elState.textContent = hotwaterOn ? "Hot water: on" : "Hot water: off";
  }

  const temperature = latestStatus.temperature;
  const temperatureValue = temperature ? parseFloat(temperature) : NaN;
  if (temperature && temperature !== "NO_READING" && !Number.isNaN(temperatureValue)) {
    elTemperature.textContent = `${temperature}°C`;
    elTemperature.className = temperatureClass(temperatureValue);
  } else {
    elTemperature.textContent = "";
    elTemperature.className = "";
  }

  const lastConfirmed = loadLastConfirmed("hotwater");
  const lastConfirmedStillFresh = lastConfirmed && Date.now() - lastConfirmed.at < lastConfirmed.displayForMs;
  elLastCommand.textContent = !pending && lastConfirmedStillFresh ? `Last command (hot water ${lastConfirmed.desiredState}) succeeded, confirmed ${formatAgo(lastConfirmed.at / 1000)}` : "";

  elLastHeard.textContent = latestStatus.received_at ? `Last heard from the house ${formatAgo(latestStatus.received_at)}` : "";

  renderScreen();
  renderZoneBoosts();
}

async function refresh() {
  try {
    const response = await apiFetch("status/latest");
    latestStatus = await response.json();
    elError.textContent = "";
  } catch (err) {
    if (getApiKey()) {
      elError.textContent = "Couldn't reach the house - " + err.message;
    }
    return;
  }
  render();
}

async function setDesiredState(desiredState) {
  if (!latestStatus || !latestStatus["boot-id"]) {
    elError.textContent = "No boot-id yet - wait for a status update first.";
    return;
  }
  elError.textContent = "";
  try {
    const response = await apiFetch("desired-state", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ "desired-state": desiredState, "boot-id": latestStatus["boot-id"] }),
    });
    const id = (await response.text()).trim();
    const displayForMs = desiredState === "on" ? HOT_WATER_ON_DURATION_MS : INSTANT_CONFIRMATION_DISPLAY_MS;
    savePending("hotwater", { id, desiredState, since: Date.now(), displayForMs });
    render();
  } catch (err) {
    if (getApiKey()) {
      elError.textContent = "Couldn't set desired state - " + err.message;
    }
  }
}

async function setZoneBoost(zoneNumber, cancel) {
  if (!latestStatus || !latestStatus["boot-id"]) {
    elError.textContent = "No boot-id yet - wait for a status update first.";
    return;
  }
  elError.textContent = "";
  try {
    const response = await apiFetch("desired-state", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ zone: zoneNumber, "boot-id": latestStatus["boot-id"], cancel }),
    });
    const id = (await response.text()).trim();
    const displayForMs = cancel ? INSTANT_CONFIRMATION_DISPLAY_MS : ZONE_BOOST_DURATION_MS;
    savePending(`zone-${zoneNumber}`, { id, cancel, since: Date.now(), displayForMs });
    render();
  } catch (err) {
    if (getApiKey()) {
      elError.textContent = "Couldn't set zone boost - " + err.message;
    }
  }
}

function startPolling() {
  if (pollTimer) return;
  refresh();
  pollTimer = setInterval(refresh, POLL_INTERVAL_MS);
}

function stopPolling() {
  clearInterval(pollTimer);
  pollTimer = null;
}

elBoost.addEventListener("click", () => setDesiredState("on"));
elCancel.addEventListener("click", () => setDesiredState("off"));
elChangeKey.addEventListener("click", () => showKeySetup());

elKeySave.addEventListener("click", () => {
  const key = elKeyInput.value.trim();
  if (!key) {
    elKeyError.textContent = "Enter a key first.";
    return;
  }
  setApiKey(key);
  showDashboard();
});

elKeyInput.addEventListener("keydown", (event) => {
  if (event.key === "Enter") elKeySave.click();
});

if ("serviceWorker" in navigator) {
  navigator.serviceWorker.register("sw.js");
}

if (getApiKey()) {
  showDashboard();
} else {
  showKeySetup();
}
