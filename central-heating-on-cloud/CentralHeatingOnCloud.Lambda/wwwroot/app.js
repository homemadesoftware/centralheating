// Talks to the two app-facing endpoints on this same API - see Routes.cs
// (MapLatestStatus/MapSetDesiredState) and QUACK.md for the field names
// below (hotwater, boot-id, fulfilled-state-id, received_at, zb1..zb5,
// hwb). /desired-state is one endpoint for the whole desired state - a
// request sets either DesiredState (hot water) or Zone/Cancel (a zone
// boost), never both.
//
// The API key is entered on first use and kept in this device's
// localStorage (see API_KEY_STORAGE_KEY below) - never hardcoded here, so
// there's nothing sensitive in this file itself.

const API_KEY_STORAGE_KEY = "centralheating.apiKey";
const POLL_INTERVAL_MS = 15000;
const ZONE_KEYS = ["z1", "z2", "z3", "z4", "z5"];
const ACTUATOR_KEYS = ["o1", "o2", "o3", "o4", "o5", "o6", "hw", "boiler"];

// How long an optimistic "Sending…" pill stays up after a click, in case a
// request is slow or drops - the real state (read off latestStatus below)
// always wins the moment the next poll lands, so this is just a ceiling,
// not a guess about how long a boost lasts.
const PENDING_TIMEOUT_MS = 20000;

// Zone numbering is the wire protocol (QUACK.md); these names are
// display-only, per ProcessHeating()'s actual zone->output wiring
// (Common/CentralHeating.c): z1 drives o1+o2 (entrance+living room are on
// one zone input, and o1/o2 always agree, so o1 alone is representative),
// z2->o3, z3->o4, z4->o5. Zone 5 (->o6) has no room wired to it yet, so
// it's left out of CARDS entirely below.
const CARDS = [
  { id: "hotwater", label: "Hot water", kind: "hotwater" },
  { id: "zone-1", label: "Entrance + Living room", kind: "zone", zoneNumber: 1, outputKey: "o1" },
  { id: "zone-2", label: "Kids bedrooms", kind: "zone", zoneNumber: 2, outputKey: "o3" },
  { id: "zone-3", label: "Master bedroom", kind: "zone", zoneNumber: 3, outputKey: "o4" },
  { id: "zone-4", label: "Study", kind: "zone", zoneNumber: 4, outputKey: "o5" },
];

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
const elTemperature = document.getElementById("temperature");
const elSubtitle = document.getElementById("subtitle");
const elCards = document.getElementById("cards");
const elError = document.getElementById("error");
const elToggleDiagnostics = document.getElementById("toggle-diagnostics");
const elDiagnostics = document.getElementById("diagnostics");
const elScreenZones = document.getElementById("screen-zones");
const elScreenActuators = document.getElementById("screen-actuators");
const elDiagnosticsMeta = document.getElementById("diagnostics-meta");
const elChangeKey = document.getElementById("change-key");

let latestStatus = null;
let pollTimer = null;

// Ephemeral, in-memory only (never localStorage) - just bridges the gap
// between a click and the next poll landing. Keyed by card id.
const pendingSince = {};

function getApiKey() {
  return localStorage.getItem(API_KEY_STORAGE_KEY);
}

function setApiKey(key) {
  localStorage.setItem(API_KEY_STORAGE_KEY, key);
}

function clearApiKey() {
  localStorage.removeItem(API_KEY_STORAGE_KEY);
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

function formatRemaining(ms) {
  const minutes = Math.max(1, Math.round(ms / 60000));
  return `${minutes}m left`;
}

function renderCell(key) {
  const on = latestStatus[key] === "on";
  const span = document.createElement("span");
  span.className = "cell" + (on ? " on" : "");
  span.textContent = key.toUpperCase();
  return span;
}

function renderDiagnostics() {
  elScreenZones.replaceChildren(...ZONE_KEYS.map(renderCell));
  elScreenActuators.replaceChildren(...ACTUATOR_KEYS.map(renderCell));

  const lines = [
    `boot-id: ${latestStatus["boot-id"] ?? "—"}`,
    `fulfilled-state-id: ${latestStatus["fulfilled-state-id"] ?? "—"}`,
    `version: ${latestStatus.version ?? "—"}`,
    `uptime: ${latestStatus.uptime ? `${Math.round(latestStatus.uptime / 60)}m` : "—"}`,
    ...CARDS.map((card) => {
      const ms = parseFloat(card.kind === "hotwater" ? latestStatus.hwb : latestStatus[`zb${card.zoneNumber}`]);
      return `${card.id} remaining: ${Number.isFinite(ms) ? `${ms}ms` : "—"}`;
    }),
  ];
  elDiagnosticsMeta.replaceChildren(
    ...lines.map((line) => {
      const div = document.createElement("div");
      div.textContent = line;
      return div;
    })
  );
}

// A card's truth is read straight off the heartbeat: "on" from hotwater/o*
// (already the effective, boost-OR-thermostat state - see
// ProcessHeating()/GetZoneActiveStates in Common/CentralHeating.c) and
// "boosted, Nm left" from hwb/zb1..zb5, both ground truth from the Pico's
// own clock at send time. The only thing this page still guesses is
// whether a just-clicked request has landed yet, for up to
// PENDING_TIMEOUT_MS - see pendingSince above.
function cardViewModel(card) {
  const remainingMs = parseFloat(card.kind === "hotwater" ? latestStatus.hwb : latestStatus[`zb${card.zoneNumber}`]) || 0;
  const isBoosted = remainingMs > 0;
  const isOn = card.kind === "hotwater" ? latestStatus.hotwater === "on" : latestStatus[card.outputKey] === "on";

  const since = pendingSince[card.id];
  const isPending = since && Date.now() - since < PENDING_TIMEOUT_MS;

  let pillText;
  let pillClass;
  if (isPending && !isBoosted) {
    pillText = "Sending…";
    pillClass = "pill-off";
  } else if (isBoosted) {
    pillText = `Boosted · ${formatRemaining(remainingMs)}`;
    pillClass = "pill-boosted";
  } else if (isOn) {
    pillText = card.kind === "hotwater" ? "On" : "Heating";
    pillClass = "pill-on";
  } else {
    pillText = "Off";
    pillClass = "pill-off";
  }

  if (isPending && (isBoosted || (!isOn && card.kind !== "hotwater"))) {
    delete pendingSince[card.id];
  }

  return { isBoosted, pillText, pillClass };
}

function renderCards() {
  const rows = CARDS.map((card) => {
    const { isBoosted, pillText, pillClass } = cardViewModel(card);

    const row = document.createElement("div");
    row.className = "card";

    const topRow = document.createElement("div");
    topRow.className = "card-row";

    const label = document.createElement("span");
    label.className = "card-label";
    label.textContent = card.label;
    topRow.appendChild(label);

    const pill = document.createElement("span");
    pill.className = `pill ${pillClass}`;
    pill.textContent = pillText;
    topRow.appendChild(pill);

    row.appendChild(topRow);

    const actions = document.createElement("div");
    actions.className = "card-actions";

    [15, 30].forEach((minutes) => {
      const button = document.createElement("button");
      button.textContent = `+${minutes} min`;
      button.addEventListener("click", () => requestBoost(card, minutes));
      actions.appendChild(button);
    });

    if (isBoosted) {
      const cancelButton = document.createElement("button");
      cancelButton.className = "cancel-button";
      cancelButton.textContent = "Cancel";
      cancelButton.addEventListener("click", () => cancelBoost(card));
      actions.appendChild(cancelButton);
    }

    row.appendChild(actions);
    return row;
  });

  elCards.replaceChildren(...rows);
}

function render() {
  if (!latestStatus) {
    elTemperature.textContent = "…";
    elSubtitle.textContent = "";
    return;
  }

  const temperature = latestStatus.temperature;
  const temperatureValue = temperature ? parseFloat(temperature) : NaN;
  if (temperature && temperature !== "NO_READING" && !Number.isNaN(temperatureValue)) {
    elTemperature.textContent = "";
    const value = document.createTextNode(temperature);
    elTemperature.appendChild(value);
    const unit = document.createElement("span");
    unit.className = "unit";
    unit.textContent = "°C";
    elTemperature.appendChild(unit);
    elTemperature.className = temperatureClass(temperatureValue);
  } else {
    elTemperature.textContent = "—";
    elTemperature.className = "";
  }

  elSubtitle.textContent = latestStatus.received_at
    ? `Hot Water Temp · last heard from the house ${formatAgo(latestStatus.received_at)}`
    : "Hot Water Temp";

  renderCards();
  renderDiagnostics();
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

async function requestBoost(card, minutes) {
  if (!latestStatus || !latestStatus["boot-id"]) {
    elError.textContent = "No boot-id yet - wait for a status update first.";
    return;
  }
  elError.textContent = "";
  try {
    const body =
      card.kind === "hotwater"
        ? { "desired-state": "on", "boot-id": latestStatus["boot-id"], "duration-minutes": minutes }
        : { zone: card.zoneNumber, "boot-id": latestStatus["boot-id"], "duration-minutes": minutes };

    await apiFetch("desired-state", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    });
    pendingSince[card.id] = Date.now();
    render();
  } catch (err) {
    if (getApiKey()) {
      elError.textContent = "Couldn't set the boost - " + err.message;
    }
  }
}

async function cancelBoost(card) {
  if (!latestStatus || !latestStatus["boot-id"]) {
    elError.textContent = "No boot-id yet - wait for a status update first.";
    return;
  }
  elError.textContent = "";
  try {
    const body =
      card.kind === "hotwater"
        ? { "desired-state": "none", "boot-id": latestStatus["boot-id"] }
        : { zone: card.zoneNumber, "boot-id": latestStatus["boot-id"], cancel: true };

    await apiFetch("desired-state", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    });
    pendingSince[card.id] = Date.now();
    render();
  } catch (err) {
    if (getApiKey()) {
      elError.textContent = "Couldn't cancel the boost - " + err.message;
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

elToggleDiagnostics.addEventListener("click", () => {
  elDiagnostics.hidden = !elDiagnostics.hidden;
  elToggleDiagnostics.textContent = elDiagnostics.hidden ? "Diagnostics" : "Hide diagnostics";
});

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
