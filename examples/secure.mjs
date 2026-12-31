import {
  createCipheriv,
  createDecipheriv,
  createHash,
  createPublicKey,
  diffieHellman,
  generateKeyPairSync,
  hkdfSync,
} from "node:crypto";
import WebSocket from "ws";

const NAME = "AGGL Platform WS 1";
const PLATFORM_KEY = Buffer.from("br9rKCGqARluheQ2joPg3MZc/o+CzLpvj60NVSBn1RU=", "base64");
const DER = Buffer.from("302a300506032b656e032100", "hex");

const publicKey = (raw) =>
  createPublicKey({
    key: Buffer.concat([DER, raw]),
    format: "der",
    type: "spki",
  });

function nonce(count) {
  const bytes = Buffer.alloc(12);
  bytes.writeBigUInt64BE(count, 4);
  return bytes;
}

/** Opens an encrypted connection. `onMessage(message, send)` gets every message. */
export function connectSecure(address, headers, onMessage, onClose) {
  const socket = new WebSocket(address, { headers });
  const once = generateKeyPairSync("x25519");
  const own = once.publicKey
    .export({ format: "der", type: "spki" })
    .subarray(-32);
  let outKey, inKey, code;
  let sent = 0n;
  let received = 0n;

  function send(message) {
    const cipher = createCipheriv("aes-256-gcm", outKey, nonce(sent++));
    // The first byte says what is inside: 0 for JSON, 1 for a photo or a frame.
    const body = Buffer.isBuffer(message)
      ? Buffer.concat([Buffer.from([1]), message])
      : Buffer.concat([Buffer.from([0]), Buffer.from(JSON.stringify(message))]);
    socket.send(
      Buffer.concat([cipher.update(body), cipher.final(), cipher.getAuthTag()]),
    );
  }

  function agree(theirs) {
    if (theirs.length !== 32) throw new Error("Wrong key");
    const mix = (raw) =>
      diffieHellman({
        privateKey: once.privateKey,
        publicKey: publicKey(raw),
      });
    const secret = Buffer.concat([mix(theirs), mix(PLATFORM_KEY)]);
    const salt = createHash("sha256")
      .update(Buffer.concat([Buffer.from(NAME), PLATFORM_KEY, own, theirs]))
      .digest();
    const keys = Buffer.from(hkdfSync("sha256", secret, salt, NAME, 64));
    outKey = keys.subarray(0, 32);
    inKey = keys.subarray(32);
  }

  function open(data) {
    const cipher = createDecipheriv("aes-256-gcm", inKey, nonce(received++), {
      authTagLength: 16,
    });
    cipher.setAuthTag(data.subarray(-16));
    const body = Buffer.concat([
      cipher.update(data.subarray(0, -16)),
      cipher.final(),
    ]);
    return JSON.parse(body.subarray(1));
  }

  socket.on("open", () => socket.send(Buffer.concat([Buffer.from([1]), own])));
  socket.on("message", (data) => {
    try {
      if (!inKey) return agree(data);
      const message = open(data);
      if (message.type === "closed") code = message.code;
      else onMessage(message, send);
    } catch {
      // Someone changed the message, or this is not Platform.
      socket.terminate();
    }
  });
  socket.on("error", (error) => console.log(error.message));
  // Trust only the code that came encrypted.
  socket.on("close", () => onClose(code));
  return { send, close: () => socket.close() };
}
