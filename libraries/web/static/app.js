const out = document.getElementById("ws");
const proto = location.protocol === "https:" ? "wss://" : "ws://";
const ws = new WebSocket(proto + location.host + "/ws");
ws.onopen = () => { out.textContent = "connected"; ws.send("hello"); };
ws.onmessage = (e) => { out.textContent = e.data; };
ws.onclose = () => { out.textContent = "closed"; };
fetch("/static/data.json").then(r => r.json()).then(d => console.log("static json", d));
