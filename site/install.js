// "Check my chip": asks the board which ESP32-P4 silicon it has, so the right
// one of the two install buttons gets picked. esptool-js talks to the ROM
// bootloader over Web Serial, reads the chip's version from its eFuses and
// resets the board; nothing is written. ESP Web Tools then asks for the port
// again for the install itself.
const ESPTOOL = "https://cdn.jsdelivr.net/npm/esptool-js@0.7.1/bundle.js";

const btn = document.getElementById("detect");
const out = document.getElementById("detect-out");

function say(text, cls) {
  out.textContent = text;
  out.className = cls || "";
}

function pick(profile) {
  for (const p of ["rev1_3", "rev3_x"]) {
    const b = document.querySelector(`#choice-${p} [slot="activate"]`);
    if (b) b.classList.toggle("pick", p === profile);
  }
}

if (!("serial" in navigator)) {
  btn.disabled = true;
  say("This browser has no Web Serial. Use Chrome or Edge on a computer.", "bad");
} else {
  btn.addEventListener("click", async () => {
    let port;
    try {
      port = await navigator.serial.requestPort();
    } catch {
      return; // the person closed the port picker
    }
    btn.disabled = true;
    say("Talking to the board…");
    let transport;
    try {
      const { ESPLoader, Transport } = await import(ESPTOOL);
      transport = new Transport(port, false);
      const quiet = { clean() {}, writeLine() {}, write() {} };
      const loader = new ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal: quiet });
      await loader.detectChip("default_reset");
      const name = loader.chip && loader.chip.CHIP_NAME;
      if (name !== "ESP32-P4") {
        say(`This is an ${name || "unknown chip"}, not an ESP32-P4. Is it the right port?`, "bad");
        pick(null);
      } else {
        const major = await loader.chip.getMajorChipVersion(loader);
        const minor = await loader.chip.getMinorChipVersion(loader);
        const profile = major >= 3 ? "rev3_x" : "rev1_3";
        say(`ESP32-P4, chip v${major}.${minor}: use “Install for chip ${major >= 3 ? "v3.x" : "v1.x"}”.`, "ok");
        pick(profile);
      }
      try { await loader.after("hard_reset"); } catch { /* the board restarts anyway on unplug */ }
    } catch (e) {
      say(`Could not read the chip (${e && e.message ? e.message : e}). Is it the UART port, behind the CH340?`, "bad");
    } finally {
      try { if (transport) await transport.disconnect(); } catch { /* already closed */ }
      btn.disabled = false;
    }
  });
}
