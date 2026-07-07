const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');

const rootDir = __dirname;
const clients = new Set();
const latestById = new Map();

function safeNumber(value) {
    const parsed = Number(value);
    return Number.isFinite(parsed) ? parsed : null;
}

function normalizeTelemetry(source, raw) {
    const id = String(source.ID ?? source.id ?? source.deviceId ?? source.DEVICE_ID ?? 'UNKNOWN').trim() || 'UNKNOWN';

    return {
        id,
        latitude: safeNumber(source.LAT ?? source.lat),
        longitude: safeNumber(source.LON ?? source.lon),
        altitude: safeNumber(source.ALT ?? source.alt),
        temperature: safeNumber(source.TEMP ?? source.temp),
        battery: safeNumber(source.BAT ?? source.bat ?? source.battery),
        sos: String(source.SOS ?? source.sos ?? '0') === '1',
        fall: String(source.FALL ?? source.fall ?? '0') === '1',
        ack: String(source.ACK ?? source.ack ?? '0') === '1',
        alert: String(source.ALERT ?? source.alert ?? '0') === '1',
        raw: raw || null,
        receivedAt: new Date().toISOString()
    };
}

function parseTelemetry(rawValue) {
    const raw = String(rawValue || '').trim();
    if (!raw) {
        return null;
    }

    if (raw.startsWith('{')) {
        try {
            return normalizeTelemetry(JSON.parse(raw), raw);
        } catch {
            return null;
        }
    }

    const parts = raw.split(',');
    const fields = {};

    for (const part of parts) {
        const [key, ...rest] = part.split('=');
        if (!key || rest.length === 0) {
            continue;
        }

        fields[key.trim().toUpperCase()] = rest.join('=').trim();
    }

    return normalizeTelemetry(fields, raw);
}

function serializeState() {
    return {
        trekkers: Array.from(latestById.values())
    };
}

function sendFile(res, filePath) {
    fs.readFile(filePath, (error, data) => {
        if (error) {
            res.writeHead(404, { 'Content-Type': 'text/plain' });
            res.end('Not found');
            return;
        }

        const ext = path.extname(filePath).toLowerCase();
        const contentType = {
            '.html': 'text/html; charset=utf-8',
            '.js': 'text/javascript; charset=utf-8',
            '.css': 'text/css; charset=utf-8',
            '.json': 'application/json; charset=utf-8',
            '.png': 'image/png',
            '.jpg': 'image/jpeg',
            '.jpeg': 'image/jpeg',
            '.svg': 'image/svg+xml'
        }[ext] || 'application/octet-stream';

        res.writeHead(200, { 'Content-Type': contentType });
        res.end(data);
    });
}

function broadcast(payload) {
    const message = `data: ${JSON.stringify(payload)}\n\n`;
    for (const client of clients) {
        client.write(message);
    }
}

function readBody(req, callback) {
    let body = '';
    req.on('data', chunk => {
        body += chunk;
        if (body.length > 1e6) {
            req.destroy();
        }
    });
    req.on('end', () => callback(body));
}

const server = http.createServer((req, res) => {
    if (req.method === 'OPTIONS') {
        res.writeHead(204, {
            'Access-Control-Allow-Origin': '*',
            'Access-Control-Allow-Methods': 'GET,POST,OPTIONS',
            'Access-Control-Allow-Headers': 'Content-Type'
        });
        res.end();
        return;
    }

    if (req.url === '/events') {
        res.writeHead(200, {
            'Content-Type': 'text/event-stream',
            'Cache-Control': 'no-cache',
            'Connection': 'keep-alive',
            'Access-Control-Allow-Origin': '*'
        });
        res.write('\n');
        clients.add(res);
        req.on('close', () => clients.delete(res));
        return;
    }

    if (req.url === '/state' && req.method === 'GET') {
        res.writeHead(200, {
            'Content-Type': 'application/json; charset=utf-8',
            'Access-Control-Allow-Origin': '*'
        });
        res.end(JSON.stringify(serializeState()));
        return;
    }

    if (req.url === '/ingest' && req.method === 'POST') {
        readBody(req, body => {
            const contentType = String(req.headers['content-type'] || '').toLowerCase();
            let payload = null;

            if (contentType.includes('application/json')) {
                try {
                    payload = normalizeTelemetry(JSON.parse(body || '{}'), body);
                } catch {
                    payload = null;
                }
            } else {
                payload = parseTelemetry(body);
            }

            if (!payload) {
                res.writeHead(400, {
                    'Content-Type': 'application/json; charset=utf-8',
                    'Access-Control-Allow-Origin': '*'
                });
                res.end(JSON.stringify({ ok: false, error: 'Invalid telemetry payload' }));
                return;
            }

            latestById.set(payload.id, payload);
            broadcast({ type: 'telemetry', payload, snapshot: serializeState() });

            res.writeHead(200, {
                'Content-Type': 'application/json; charset=utf-8',
                'Access-Control-Allow-Origin': '*'
            });
            res.end(JSON.stringify({ ok: true, payload }));
        });
        return;
    }

    const requestedPath = req.url === '/' ? '/index.html' : req.url;
    const filePath = path.resolve(rootDir, `.${decodeURIComponent(requestedPath)}`);

    if (!filePath.startsWith(rootDir)) {
        res.writeHead(403, { 'Content-Type': 'text/plain' });
        res.end('Forbidden');
        return;
    }

    sendFile(res, filePath);
});

server.listen(3000, () => {
    console.log('Dashboard running at http://localhost:3000');
    console.log('POST ESP32 telemetry to http://localhost:3000/ingest');
});