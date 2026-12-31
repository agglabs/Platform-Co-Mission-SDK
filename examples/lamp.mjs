// npm install ws
// The first time: node lamp.mjs "ABCD EFGH 2345 6789"
import { existsSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import WebSocket from "ws";

const SERVER = "https://platform-api.agglabs.com";
const TOKEN_FILE = "token.txt";
const headers = { "User-Agent": "desk-lamp/1" };

const lamp = { on: false };
const done = []; // commands that already ran
let wait = 1;

// 1. Trade the key for a token. Only once.
async function add(key) {
  const answer = await fetch(`${SERVER}/api/device/pair`, {
    method: "POST",
    headers: { ...headers, "Content-Type": "application/json" },
    body: JSON.stringify({
      key,
      model: "Desk lamp",
      device: "custom",
      serial: "LAMP-0001",
    }),
  });
  if (answer.status !== 201) throw new Error("The key is wrong or too old.");
  const { token } = await answer.json();
  writeFileSync(TOKEN_FILE, token, { mode: 0o600 });
}

function connect() {
  const token = readFileSync(TOKEN_FILE, "utf8");
  const socket = new WebSocket(
    `${SERVER.replace("http", "ws")}/api/device/socket`,
    { headers: { ...headers, Authorization: `Bearer ${token}` } },
  );
  const send = (message) => socket.send(JSON.stringify(message));

  // 3. Send the values.
  const sendState = () =>
    send({
      type: "state",
      settings: { lamp: lamp.on },
      readings: { temperature: 21 + Math.round(Math.random() * 10) / 10 },
    });

  let timer;
  let removed = false;
  socket.on("open", () => {
    wait = 1;
    // 2. Say what should be on the page.
    send({
      type: "about",
      device: "custom",
      model: "Desk lamp",
      serial: "LAMP-0001",
      icon: "lightbulb",
      readings: [{ name: "temperature", label: "Temperature", unit: "°C" }],
      commands: [{ name: "blink", label: "Blink", variant: "primary" }],
      settings: [{ name: "lamp", type: "switch", label: "Lamp" }],
    });
    sendState();
    timer = setInterval(sendState, 1000);
  });

  // 4. Answer clicks.
  socket.on("message", (data) => {
    const message = JSON.parse(data);
    if (message.type === "command") {
      if (!done.includes(message.id)) {
        done.push(message.id);
        console.log("Running", message.command);
      }
      send({ type: "done", id: message.id });
    }
    if (message.type === "settings") {
      const { lamp: on } = message.values;
      if (typeof on === "boolean") lamp.on = on;
      console.log("The lamp is", lamp.on ? "on" : "off");
      sendState();
    }
  });

  socket.on("unexpected-response", (_, answer) => {
    removed = answer.statusCode === 401;
    socket.terminate();
  });
  socket.on("error", (error) => console.log(error.message));

  // 5. Come back after a break, but not when the device was removed.
  socket.on("close", (code) => {
    clearInterval(timer);
    if (removed || code === 4403) {
      rmSync(TOKEN_FILE);
      return console.log("The device was removed. Take a new key.");
    }
    setTimeout(connect, wait * 1000);
    wait = Math.min(wait * 2, 30);
  });
}

if (process.argv[2]) await add(process.argv[2]);
if (existsSync(TOKEN_FILE)) connect();
else console.log("Start it with a key from Platform.");
