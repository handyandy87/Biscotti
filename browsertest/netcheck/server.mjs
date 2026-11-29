// Serves the netcheck page and what it talks to, with nothing but Node:
//   /            the page
//   /ws          WebSocket echo, text and binary, and a close with the code the page asks for
//   /chunks      four chunks 300 ms apart, so a streamed body shows the first before the last
//   /slow        answers after 3 s, for AbortSignal.timeout
//   /events      three server-sent events
//   /echo        a POST body's length and byte sum
//
//   node server.mjs [port]     prints "netcheck: http://<address>:<port>/" for each address
//
// The console opens that address in Biscotti Web. Plain http and ws, no TLS.
import crypto from 'node:crypto';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const page = fs.readFileSync(path.join(here, 'index.html'));

function frame(opcode, payload) {
    const length = payload.length;
    let header;
    if (length < 126) {
        header = Buffer.from([0x80 | opcode, length]);
    } else if (length < 65536) {
        header = Buffer.alloc(4);
        header[0] = 0x80 | opcode;
        header[1] = 126;
        header.writeUInt16BE(length, 2);
    } else {
        header = Buffer.alloc(10);
        header[0] = 0x80 | opcode;
        header[1] = 127;
        header.writeBigUInt64BE(BigInt(length), 2);
    }
    return Buffer.concat([header, payload]);
}

// Echoes every message back with its own opcode. Continuation frames are joined first.
function echo(socket) {
    let pending = Buffer.alloc(0);
    let message = [];
    let messageOpcode = 0;
    socket.on('data', (data) => {
        pending = Buffer.concat([pending, data]);
        for (;;) {
            if (pending.length < 2)
                return;
            const fin = pending[0] & 0x80;
            const opcode = pending[0] & 0x0f;
            const masked = pending[1] & 0x80;
            let length = pending[1] & 0x7f;
            let offset = 2;
            if (length === 126) {
                if (pending.length < 4)
                    return;
                length = pending.readUInt16BE(2);
                offset = 4;
            } else if (length === 127) {
                if (pending.length < 10)
                    return;
                length = Number(pending.readBigUInt64BE(2));
                offset = 10;
            }
            const maskOffset = offset;
            if (masked)
                offset += 4;
            if (pending.length < offset + length)
                return;
            const payload = Buffer.from(pending.subarray(offset, offset + length));
            if (masked) {
                for (let i = 0; i < payload.length; i++)
                    payload[i] ^= pending[maskOffset + (i % 4)];
            }
            pending = pending.subarray(offset + length);
            if (opcode === 8) {
                socket.end(frame(8, payload));
                return;
            }
            if (opcode === 9) {
                socket.write(frame(10, payload));
                continue;
            }
            if (opcode !== 0)
                messageOpcode = opcode;
            message.push(payload);
            if (!fin)
                continue;
            const whole = Buffer.concat(message);
            message = [];
            const text = messageOpcode === 1 ? whole.toString('utf8') : '';
            // "close <code> <reason>" asks the server to close first.
            const close = /^close (\d+) (.*)$/.exec(text);
            if (close) {
                const body = Buffer.alloc(2 + Buffer.byteLength(close[2]));
                body.writeUInt16BE(Number(close[1]), 0);
                body.write(close[2], 2);
                socket.end(frame(8, body));
                return;
            }
            socket.write(frame(messageOpcode, whole));
        }
    });
    socket.on('error', () => { });
}

export function start(port = 0) {
    const server = http.createServer((request, response) => {
        const url = new URL(request.url, 'http://x');
        if (url.pathname === '/' || url.pathname === '/index.html') {
            response.writeHead(200, { 'content-type': 'text/html; charset=utf-8', 'cache-control': 'no-store' });
            response.end(page);
        } else if (url.pathname === '/chunks') {
            response.writeHead(200, { 'content-type': 'text/plain', 'cache-control': 'no-store' });
            let sent = 0;
            const next = () => {
                response.write('chunk ' + sent + ' ' + 'x'.repeat(1000) + '\n');
                if (++sent === 4)
                    response.end();
                else
                    setTimeout(next, 300);
            };
            next();
        } else if (url.pathname === '/slow') {
            const timer = setTimeout(() => {
                response.writeHead(200, { 'content-type': 'text/plain' });
                response.end('late');
            }, 3000);
            request.on('close', () => clearTimeout(timer));
        } else if (url.pathname === '/events') {
            response.writeHead(200, { 'content-type': 'text/event-stream', 'cache-control': 'no-store' });
            let sent = 0;
            const timer = setInterval(() => {
                response.write('id: ' + sent + '\ndata: event ' + sent + '\n\n');
                if (++sent === 3) {
                    clearInterval(timer);
                    response.write('event: done\ndata: done\n\n');
                }
            }, 100);
            request.on('close', () => clearInterval(timer));
        } else if (url.pathname === '/echo' && request.method === 'POST') {
            let length = 0;
            let sum = 0;
            request.on('data', (data) => {
                length += data.length;
                for (const byte of data)
                    sum = (sum + byte) >>> 0;
            });
            request.on('end', () => {
                response.writeHead(200, { 'content-type': 'application/json' });
                response.end(JSON.stringify({ length, sum }));
            });
        } else {
            response.writeHead(404);
            response.end();
        }
    });
    server.on('upgrade', (request, socket) => {
        const key = request.headers['sec-websocket-key'];
        if (new URL(request.url, 'http://x').pathname !== '/ws' || !key) {
            socket.destroy();
            return;
        }
        const accept = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
        socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + accept + '\r\n\r\n');
        echo(socket);
    });
    return new Promise((resolve) => server.listen(port, () => resolve(server)));
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
    const server = await start(Number(process.argv[2] || 8790));
    const port = server.address().port;
    for (const list of Object.values(os.networkInterfaces())) {
        for (const address of list) {
            if (address.family === 'IPv4')
                console.log('netcheck: http://' + address.address + ':' + port + '/');
        }
    }
}
