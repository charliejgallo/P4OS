# Central MQTT (`aos.mqttx`)

An MQTT explorer, and a broker of the board's own bridged to another broker.

- **Explore:** the topics of a broker as a live tree, one level at a time:
  each folder says how many topics and messages it holds and when the last
  one came, and a row lights up when a message lands in it. A search makes
  it a flat list of every topic with that text in its name; the chips keep
  the retained ones, the numbers, JSON or text, or hide `$SYS`. A topic
  opens into its value (JSON put in lines), its facts (QoS, retained, how
  many, when, how big), its last 12 values and a chart of its numbers: the
  payload itself, or the numeric fields of a JSON object down to two levels
  (`ENERGY.Power`), one at a time. Standing, the detail is a sheet; lying
  down, the right half of the page.
- **Publish:** topic, message, QoS 0/1/2 and retain, and up to 24 saved
  publications to send again with one tap.
- **Broker:** MQTT 3.1.1 (and 3.1) on port 1883, on every interface, with an
  optional user and password; QoS 0 and 1 (a QoS 2 publish is answered as
  QoS 2 and delivered as 1), retained messages (kept on the card, in
  `mqttx_retained.bin`, across restarts), last wills, keepalive enforced at
  1.5 times, a client id taken over by a new connection, and persistent
  sessions that keep their subscriptions for a day (messages are not queued
  for a client that is away). The tab shows where it listens, its clients
  with their subscriptions, and the messages a second over the last minute.
- **Bridge:** like mosquitto's, to the broker the board's MQTT settings name
  (usually Home Assistant's) or another one. Rules `pattern direction qos
  local-prefix remote-prefix`; what came in through the bridge never goes
  back out, and what went out and comes back (a `both` rule echoes) is
  dropped for a few seconds by its topic and payload. When it connects it
  publishes there, retained, the retained messages here that its out rules
  take, and it reconnects on its own after 1, 2, 5, 10, then 30 s.
- **Connection:** where the explorer's topics come from: the board's broker,
  the system's MQTT broker (the MQTT app's settings), or any other one with
  its own connection: MQTT 3.1.1 or 5, user and password, TLS against the
  certificate bundle or a PEM from the card (`aos_tls_open_trust`), and a
  client id of its own. The system's MQTT client is never touched.

The app stays alive in the background while the broker is on (`hide()` sets
`AOS_APP_FLAG_BACKGROUND` only then) and starts with the board while it is
left on (`aos_ui_boot_start_set`). A server glyph in the status bar says the
broker is running.

## Connections

Every client of the board's broker is one of the HAL's TCP slots
(`aos_hal_tcp_*`, `AOS_TCP_SLOTS` = 10 for the whole system), and listening
takes one more. With nothing else holding slots that is **9 devices**
(measured in the simulator: the 10th is turned away when its connection is
accepted); the system's MQTT client takes one, Modbus TCP, the cameras and
other apps take theirs. "Clientes a la vez" (default 8) answers a connection
over the limit with CONNACK 3 (server unavailable). The explorer's and the
bridge's own connections go through `aos_tls_*` and take no slot.

## Settings: `mqttx.txt`

In the app's data folder (`/sdcard/data/mqttx.txt`); the portal's page edits
it too and the app reads it again when its date changes:

    src = board              explorer: board | system | custom
    ex_host, ex_port, ex_tls, ex_ver (4 | 5), ex_user, ex_client, ex_ka, ex_ca
    ex_sub = #               the explorer's filters, comma-separated
    broker = 1
    broker_port = 1883
    broker_max = 8
    broker_user =
    bridge = 1
    bridge_to = system       system | custom
    br_host, br_port, br_tls, br_ver, br_user, br_client, br_ka, br_ca
    rule = zigbee2mqtt/# both 0 "" ""
    rule = sensors/# out 0 "" "casa/"
    pub = 1 0 home/light/set<TAB>{"state":"ON"}
    id = 1a2b

The passwords are never in the file: they are the preferences `mqx_ex_pass`,
`mqx_br_pass` and `mqx_bk_pass`, which the backup without a passphrase
leaves out. The portal's page sends a password typed there straight to the
board (`secret` on the live channel) and never shows it back.

## The portal's page (`web/mqttx.js`, `#mqtt-central`)

Árbol (the tree, a topic's value, last values and chart), Publicar (and the
saved ones), Broker (the broker, the bridge, the clients) and Ajustes (the
file above, with the rules as a table). Live data through `/api/live`:
`state` every second, `tree` for the level asked with `ls <path>` or the
search `find <text>`, `topic` for the one asked with `sel <topic>`.

## Testing (simulator, fake servers only)

    tools/fake_mqtt.py --port 18830                 # the other broker (the house)
    tools/fake_mqtt.py --port 18840 --certs <dir> --tls-port 18883 \
        --user tester --password test-only          # TLS and MQTT 5 for the explorer

In the simulator's preferences, `mqtt_host=127.0.0.1` and `mqtt_port=18830`
(the system's MQTT settings, which the bridge follows), and in
`sim/sim_fs/data/mqttx.txt` the broker on port 18831 with the bridge on and
the rules the tests expect:

    rule = bidir/# both 1
    rule = sensors/# out 0 "" "casa/"
    rule = cmd/# in 0 "casa/" "remote/"

Then:

    apps/mqttx/tools/mqx_test.py --port 18831 --remote-port 18830
    apps/mqttx/tools/fake_devices.py --port 18831     # five devices, for the screenshots

`mqx_test.py` checks CONNECT (3.1.1, 3.1, a refused 5, a wrong password),
QoS 0/1/2, `+` and `#`, `$SYS` out of reach, UNSUBSCRIBE, retained messages
(and deleting them), wills (and none after DISCONNECT), keepalive, takeover,
persistent sessions, a 100 KB payload, 2000 messages in a row, the bridge
both ways with prefixes and without echoes, and how many clients fit at
once. A TLS run of the explorer wants `P4_SIM_EXTRA_CA=<dir>/ca.pem`, or the
PEM given as its own certificate in Conexión.

Development: `MQX_TAB=<0..3>` opens a tab, `MQX_OPEN=<topic>` a topic,
`MQX_PATH=<path>` a folder of the tree.
