const fallbackCenter = [77.49554, 12.91016];
const knownTrackerIds = ['T01', 'T02', 'T03'];
const trekkerData = Object.create(null);
let activeTrekkerId = null;
let map = null;

function makeDefaultTrekker(id) {
    return {
        id,
        name: `Trekker ${id}`,
        online: false,
        lngLat: [...fallbackCenter],
        temperature: null,
        altitude: null,
        battery: null,
        sos: false,
        fall: false,
        lastSeenAt: 0,
        raw: '',
        marker: null
    };
}

function ensureTrekker(id) {
    if (!trekkerData[id]) {
        trekkerData[id] = makeDefaultTrekker(id);
    }
    return trekkerData[id];
}

function getTrackerIds() {
    return Object.keys(trekkerData).sort();
}

function isValidCoordinatePair(lon, lat) {
    return Number.isFinite(lon) && Number.isFinite(lat);
}

function formatTemperature(value) {
    return Number.isFinite(value) ? `${value.toFixed(1)} °C` : 'N/A';
}

function formatAltitude(value) {
    return Number.isFinite(value) ? `${value.toFixed(1)} m` : 'N/A';
}

function formatBattery(value) {
    return Number.isFinite(value) ? `${Math.round(value)} %` : 'N/A';
}

function formatLastSeen(timestamp) {
    if (!timestamp) {
        return 'Waiting for data';
    }

    return new Date(timestamp).toLocaleTimeString();
}

function setConnectionStatus(text, mode) {
    const statusEl = document.getElementById('connection-status');
    if (!statusEl) {
        return;
    }

    statusEl.textContent = text;
    statusEl.dataset.mode = mode;
}

function parseInboundTelemetry(payload) {
    const id = String(payload.id ?? payload.ID ?? payload.deviceId ?? payload.DEVICE_ID ?? 'UNKNOWN').trim() || 'UNKNOWN';
    const latitude = Number(payload.latitude ?? payload.lat ?? payload.LAT);
    const longitude = Number(payload.longitude ?? payload.lon ?? payload.LON);
    const altitude = Number(payload.altitude ?? payload.alt ?? payload.ALT);
    const temperature = Number(payload.temperature ?? payload.temp ?? payload.TEMP);
    const battery = Number(payload.battery ?? payload.bat ?? payload.BAT);

    return {
        id,
        latitude,
        longitude,
        altitude,
        temperature,
        battery,
        sos: String(payload.sos ?? payload.SOS ?? '0') === '1',
        fall: String(payload.fall ?? payload.FALL ?? '0') === '1',
        raw: String(payload.raw ?? payload.RAW ?? ''),
        receivedAt: payload.receivedAt ?? new Date().toISOString()
    };
}

function ensureMarker(trekker) {
    if (!map || trekker.marker) {
        return;
    }

    const markerElement = document.createElement('div');
    markerElement.className = 'trekker-marker';
    markerElement.addEventListener('click', () => selectTrekker(trekker.id));

    trekker.marker = new maplibregl.Marker({ element: markerElement })
        .setLngLat(trekker.lngLat)
        .addTo(map);
}

function updateMarkerAppearance(trekker) {
    if (!trekker.marker) {
        return;
    }

    const markerElement = trekker.marker.getElement();
    markerElement.classList.toggle('emergency', trekker.sos || trekker.fall);
    markerElement.classList.toggle('offline', !trekker.online);
}

function renderTrekkersList() {
    const listContainer = document.getElementById('trekker-list');
    if (!listContainer) {
        return;
    }

    listContainer.innerHTML = '';

    getTrackerIds().forEach(id => {
        const trekker = trekkerData[id];
        const item = document.createElement('div');
        item.className = `trekker-item ${activeTrekkerId === id ? 'active' : ''}`;
        item.id = `trekker-item-${id}`;
        item.onclick = () => selectTrekker(id);
        item.innerHTML = `
            <strong>${trekker.name}</strong>
            <div class="status ${trekker.online ? 'online' : 'offline'}">
                ${trekker.online ? '● Online' : '○ Offline'}
            </div>
            <div class="status-meta">Last seen: ${formatLastSeen(trekker.lastSeenAt)}</div>
        `;
        listContainer.appendChild(item);
    });
}

function renderTelemetryDetails(trekker) {
    const detailsContainer = document.getElementById('telemetry-details');
    if (!detailsContainer) {
        return;
    }

    if (!trekker) {
        detailsContainer.innerHTML = '<p>Select a trekker to view live telemetry.</p>';
        return;
    }

    const statusLine = trekker.online
        ? 'Live telemetry received from the server.'
        : 'No fresh packet yet. Showing the last known state.';

    detailsContainer.innerHTML = `
        <p style="margin-top:0; color:${trekker.online ? '#00ffcc' : '#ffb347'};">${statusLine}</p>
        <div class="telemetry-group">
            <div class="telemetry-label">Active Node</div>
            <div class="telemetry-value">${trekker.name}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Position</div>
            <div class="telemetry-value">${isValidCoordinatePair(trekker.lngLat[0], trekker.lngLat[1]) ? `${trekker.lngLat[1].toFixed(6)}, ${trekker.lngLat[0].toFixed(6)}` : 'N/A'}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Temperature</div>
            <div class="telemetry-value">${formatTemperature(trekker.temperature)}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Altitude</div>
            <div class="telemetry-value">${formatAltitude(trekker.altitude)}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Battery</div>
            <div class="telemetry-value">${formatBattery(trekker.battery)}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">SOS Signal</div>
            <div class="telemetry-value ${trekker.sos ? 'alert-active' : ''}">${trekker.sos ? '⚠️ SOS ALERT ACTIVE' : 'Clear'}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Fall Detection</div>
            <div class="telemetry-value ${trekker.fall ? 'alert-active' : ''}">${trekker.fall ? '🚨 FALL DETECTED' : 'Normal'}</div>
        </div>
        <div class="telemetry-group">
            <div class="telemetry-label">Last Packet</div>
            <div class="telemetry-value">${formatLastSeen(trekker.lastSeenAt)}</div>
        </div>
    `;
}

function selectTrekker(id, moveMap = true) {
    const trekker = ensureTrekker(id);
    activeTrekkerId = id;

    document.querySelectorAll('.trekker-item').forEach(el => el.classList.remove('active'));
    const targetedItem = document.getElementById(`trekker-item-${id}`);
    if (targetedItem) {
        targetedItem.classList.add('active');
    }

    if (moveMap && map && isValidCoordinatePair(trekker.lngLat[0], trekker.lngLat[1])) {
        map.flyTo({
            center: trekker.lngLat,
            zoom: 15,
            pitch: 60,
            essential: true
        });
    }

    renderTelemetryDetails(trekker);
}

function upsertTelemetry(payload) {
    const telemetry = parseInboundTelemetry(payload);
    const trekker = ensureTrekker(telemetry.id);

    trekker.name = `Trekker ${telemetry.id}`;
    trekker.online = true;
    trekker.lastSeenAt = Date.now();
    trekker.raw = telemetry.raw;

    if (Number.isFinite(telemetry.latitude) && Number.isFinite(telemetry.longitude)) {
        trekker.lngLat = [telemetry.longitude, telemetry.latitude];
    }

    if (Number.isFinite(telemetry.temperature)) {
        trekker.temperature = telemetry.temperature;
    }

    if (Number.isFinite(telemetry.altitude)) {
        trekker.altitude = telemetry.altitude;
    }

    if (Number.isFinite(telemetry.battery)) {
        trekker.battery = telemetry.battery;
    }

    trekker.sos = telemetry.sos;
    trekker.fall = telemetry.fall;

    ensureMarker(trekker);
    if (trekker.marker) {
        trekker.marker.setLngLat(trekker.lngLat);
        updateMarkerAppearance(trekker);
    }

    renderTrekkersList();

    if (!activeTrekkerId || activeTrekkerId === telemetry.id) {
        selectTrekker(telemetry.id, false);
    }
}

function markStaleTrekkers() {
    const staleAfterMs = 20000;
    let changed = false;

    Object.values(trekkerData).forEach(trekker => {
        if (trekker.online && trekker.lastSeenAt && Date.now() - trekker.lastSeenAt > staleAfterMs) {
            trekker.online = false;
            updateMarkerAppearance(trekker);
            changed = true;
        }
    });

    if (changed) {
        renderTrekkersList();
        if (activeTrekkerId) {
            renderTelemetryDetails(trekkerData[activeTrekkerId]);
        }
    }
}

async function loadSnapshot() {
    try {
        const response = await fetch('/state', { cache: 'no-store' });
        if (!response.ok) {
            throw new Error(`State request failed with ${response.status}`);
        }

        const state = await response.json();
        if (Array.isArray(state.trekkers)) {
            state.trekkers.forEach(item => upsertTelemetry(item));
        }
        setConnectionStatus('Connected to dashboard server', 'connected');
    } catch {
        setConnectionStatus('Waiting for live telemetry', 'pending');
    }
}

function connectTelemetryStream() {
    const stream = new EventSource('/events');

    stream.onopen = () => setConnectionStatus('Live telemetry stream connected', 'connected');

    stream.onmessage = event => {
        try {
            const envelope = JSON.parse(event.data);

            if (envelope.snapshot && Array.isArray(envelope.snapshot.trekkers)) {
                envelope.snapshot.trekkers.forEach(item => upsertTelemetry(item));
            } else if (envelope.payload) {
                upsertTelemetry(envelope.payload);
            }

            setConnectionStatus('Live telemetry stream active', 'connected');
        } catch {
            setConnectionStatus('Telemetry stream payload error', 'error');
        }
    };

    stream.onerror = () => setConnectionStatus('Telemetry stream reconnecting', 'error');
}

function bootstrapDashboard() {
    knownTrackerIds.forEach(id => ensureTrekker(id));
    renderTrekkersList();
    selectTrekker('T01', false);
    loadSnapshot();
    connectTelemetryStream();
    setInterval(markStaleTrekkers, 5000);
}

map = new maplibregl.Map({
    container: 'map',
    zoom: 14,
    center: fallbackCenter,
    pitch: 65,
    hash: true,
    style: {
        version: 8,
        sources: {
            osm: {
                type: 'raster',
                tiles: ['https://a.tile.openstreetmap.org/{z}/{x}/{y}.png'],
                tileSize: 256,
                attribution: '&copy; OpenStreetMap Contributors',
                maxzoom: 19
            },
            terrainSource: {
                type: 'raster-dem',
                url: 'https://tiles.mapterhorn.com/tilejson.json'
            },
            hillshadeSource: {
                type: 'raster-dem',
                url: 'https://tiles.mapterhorn.com/tilejson.json'
            }
        },
        layers: [
            { id: 'osm', type: 'raster', source: 'osm' },
            {
                id: 'hills',
                type: 'hillshade',
                source: 'hillshadeSource',
                layout: { visibility: 'visible' },
                paint: { 'hillshade-shadow-color': '#473B24' }
            }
        ],
        terrain: { source: 'terrainSource', exaggeration: 1.5 },
        sky: {}
    },
    maxZoom: 18,
    maxPitch: 85
});

map.addControl(new maplibregl.NavigationControl({ visualizePitch: true, showZoom: true, showCompass: true }));
if (maplibregl.TerrainControl) {
    map.addControl(new maplibregl.TerrainControl({ source: 'terrainSource', exaggeration: 1.5 }));
}

map.on('load', bootstrapDashboard);