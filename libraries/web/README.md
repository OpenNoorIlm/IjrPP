# ijr::web

A web framework in pure Ijr++: an HTTP/1.1 server, an HTTP/2 server (h2c and
TLS/ALPN), a Flask/Sinatra-style router, WebSocket upgrades, and the HPACK,
Huffman and framing primitives they are built from. It needs no other Ijr
library, only OpenSSL when you build it:

```
ijr-compile app.ijr --link -lssl --link -lcrypto -o app
```

## Quick start: a hello server

```ijr
import ijr::web

func Hello(HttpRequest(req)) -> HttpResponse:
    return web_text("hello, world")

func main() -> int:
    Server srv
    srv.port = 8080
    web_route(srv.router, "GET", "/", Hello)
    if web_bind(&srv) != 0: return 1
    web_run(&srv)
    return 0
```

`web_bind` binds and listens on `srv.host:srv.port`; `web_run` accepts
connections until `web_stop` is called. Run it in a `$thread` when the caller
needs to keep working, and `$join` it after `web_stop`:

```ijr
$thread t = web_run(&srv)
... do something else ...
web_stop(&srv)
$join t
```

`Server.workers` (default 1) runs that many accept loops on the shared listen
socket, so one slow client cannot monopolize the server. `Server.timeout_ms`
(default 5000) is the per-connection idle timeout. `web_run_n(&srv, n)` serves
at most `n` connections and returns (handy in tests).

## Routing: params, JSON, middleware

Patterns are whole path segments; a `:name` segment captures a value that
`web_param(req, "name")` returns:

```ijr
import ijr::web

func User(HttpRequest(req)) -> HttpResponse:
    return web_json("{\"id\": \"" + web_param(req, "id") + "\"}")

func Echo(HttpRequest(req)) -> HttpResponse:
    return web_text("echo:" + req.body)

` Pre-handler (middleware): log, then continue routing.
func LogRequest(HttpRequest(req)) -> HttpResponse:
    printl(req.method, " ", req.path)
    HttpResponse pass
    pass.status = 0          ` 0 means "continue"
    return pass

func main() -> int:
    Server srv
    web_before(srv.router, LogRequest)
    web_route(srv.router, "GET", "/user/:id", User)
    web_route(srv.router, "POST", "/echo", Echo)
    if web_bind(&srv) != 0: return 1
    web_run(&srv)
    return 0
```

A `web_before` handler that returns a nonzero status short-circuits the
request (that is how auth middleware answers 401). `web_dispatch` returns 404
when nothing matches, and an OPTIONS request without an explicit route gets an
automatic `Allow` response.

Responses are plain `HttpResponse` values:

```ijr
web_text("hello")                 ` 200, text/plain
web_json("{\"ok\": true}")         ` 200, application/json
web_status(418, "teapot")          ` any status
web_chunked(web_text("streamed"))  ` Transfer-Encoding: chunked

HttpResponse r = web_text("hi")
web_header_set(r, "X-Custom", "yes")
```

## TLS and mTLS

Set `Server.cert` and `Server.key` to PEM files before `web_bind`; every
connection (HTTP/1.1, HTTP/2 or WebSocket) is then wrapped with OpenSSL.
ALPN is negotiated: `h2` when the server runs HTTP/2, otherwise `http/1.1`.

```ijr
Server srv
srv.port = 8443
srv.cert = "cert.pem"
srv.key = "key.pem"
` optional mutual TLS: require a client certificate signed by this CA
srv.verify_client = true
srv.ca = "ca.pem"
```

Client certificates are verified against `Server.ca` only (there is no system
trust store).

## HTTP/2 and server push

`Server.h2 = true` serves HTTP/2 on every connection without TLS (h2c, prior
knowledge); over TLS, ALPN decides. Push companion resources with
`web_push_route` - they are promised with PUSH_PROMISE and served on even
streams, and a pushed response may itself push:

```ijr
Server srv
srv.h2 = true
srv.max_streams = 100        ` MAX_CONCURRENT_STREAMS we advertise/enforce
srv.max_pushes = 16         ` per-connection push budget
srv.max_header_list = 16384 ` MAX_HEADER_LIST_SIZE we advertise/enforce

web_route(srv.router, "GET", "/", Home)
web_route(srv.router, "GET", "/style.css", Style)
web_route(srv.router, "GET", "/font.css", Font)
web_push_route(srv.router, "/", "/style.css")
web_push_route(srv.router, "/style.css", "/font.css")
```

Try it with `curl --http2-prior-knowledge http://127.0.0.1:8080/`. Streams are
multiplexed, flow-controlled in both directions, prioritized (weighted round
robin over the PRIORITY dependency tree), and the peer's SETTINGS
(MAX_FRAME_SIZE, MAX_CONCURRENT_STREAMS, INITIAL_WINDOW_SIZE,
ENABLE_PUSH, HEADER_TABLE_SIZE) are respected; our own
MAX_HEADER_LIST_SIZE is advertised and enforced.
The stream state machine tracks both halves, `Expect: 100-continue` gets an
interim 100 response (HTTP/1.1 and HTTP/2), and CONNECT is routed by its
authority. A CONNECT route registered with `web_tunnel_route` is proxied
instead of dispatched: the server opens the target and copies bytes both ways
(HTTP/1.1 only; see "CONNECT tunneling" below).

## CONNECT tunneling

`web_tunnel_route(router, "host:port")` turns matching CONNECT requests into a
proxy. After a `200 Connection Established`, bytes are copied both ways
between the client socket and the target opened by `web_connect_client`
(getaddrinfo + socket + connect), for at most `Server.tunnel_max` bytes and
`Server.timeout_ms` of idleness. TLS on the client side works too.

```ijr
Server srv
web_tunnel_route(srv.router, "target.example:443")
web_tunnel_route(srv.router, "127.0.0.1:9000")
if web_bind(&srv) != 0: return 1
web_run(&srv)
```

The lower-level pieces are `web_split_authority` (host/port parsing, brackets
for IPv6) and `web_tunnel` (the bounded select loop over two fds). A CONNECT
route registered with the ordinary `web_route` keeps the old behaviour: it
just dispatches to the handler.

## WebSocket

```ijr
import ijr::web

func Echo(WebSocket*(ws), HttpRequest(req)) -> nothing:
    while ws->open:
        WebSocketFrame f = web_ws_read(ws)
        if f.opcode < 0: break
        if f.opcode == WebSocketFrame::OP_CLOSE:
            web_ws_close(ws, 1000)
            break
        else if f.opcode == WebSocketFrame::OP_PING:
            web_ws_send(ws, WebSocketFrame::OP_PONG, f.payload)
        else:
            web_ws_send(ws, f.opcode, "echo:" + f.payload)

func main() -> int:
    Server srv
    web_ws_route(srv.router, "/ws", Echo)
    if web_bind(&srv) != 0: return 1
    web_run(&srv)
    return 0
```

`web_ws_read` returns whole messages (fragmented text/binary messages are
reassembled from continuation frames) and delivers ping/pong/close frames as
they arrive, even in the middle of a fragmented message. permessage-deflate is
not implemented: the handshake declines it (no `Sec-WebSocket-Extensions`
reply), so clients fall back to plain frames.

Subprotocols are negotiated: `web_ws_route_protocols(router, "/ws", Echo,
["chat", "superchat"])` lists what a route speaks, the server picks the first
one the client offered, echoes it in `Sec-WebSocket-Protocol`, and the handler
sees it as `ws->protocol`. The client side has a matching helper:

```ijr
WebSocket ws = web_ws_connect("ws://127.0.0.1:8080/ws")
if not ws.open: return 1
web_ws_send_text(&ws, "hello")
WebSocketFrame f = web_ws_read(&ws)
web_ws_close(&ws)
```

`web_ws_connect_protocols(url, ["chat"])` offers subprotocols; the server's
choice is `ws.protocol`. Only `ws://` is handled (no `wss://`): wrap the socket
yourself for TLS.

## Cookies, sessions, multipart and templates

The app-facing helpers build on the same request/response types:

```ijr
func Upload(HttpRequest(req)) -> HttpResponse:
    array[MultipartPart] parts = web_multipart_parts(req)
    MultipartPart file = web_multipart_file(parts, "file")
    Session sess = web_session(req, "change-me")   ` signed cookie
    web_session_set(sess, "last", file.filename)
    HttpResponse r = web_text("got " + str(file.content.size()) + " bytes")
    web_set_cookie(r, "theme", "dark")
    web_session_cookie(r, sess, "change-me")
    return r
```

- Cookies: `web_cookie(req, "name")` reads a Cookie header (or
  `web_parse_cookies` for all of them); `web_set_cookie` /
  `web_set_cookie_opts` append Set-Cookie headers with Path, Domain,
  Max-Age, Expires, Secure, HttpOnly and SameSite attributes.
- Sessions: a stateless signed cookie - the name/value pairs plus an
  HMAC-SHA1 signature. Keep the secret server side; changing it invalidates
  every existing session. `web_session(req, secret)` verifies and decodes,
  `web_session_cookie` writes it back.
- Multipart: `web_multipart_parts(req)` returns each part's form `name`,
  `filename`, `content_type`, headers and raw `content`; the parser is
  bounds-checked and fuzzed.
- Templates: `web_render(tpl, ctx)` substitutes `{{name}}` (HTML-escaped)
  and `{{{name}}}` (raw), and expands `{% for x in list %}...{% endfor %}`
  (nesting allowed) over lists bound with `web_template_list`.

## The showcase app

`libraries/web/web_app.ijr` is a runnable tour of the whole API:

```
./ijr-compile libraries/web/web_app.ijr -o /tmp/web_app \
    --link -lssl --link -lcrypto
/tmp/web_app --help
/tmp/web_app 8080
/tmp/web_app 8081 --h2
/tmp/web_app 8443 --tls cert.pem key.pem [--mtls ca.pem]
/tmp/web_app 8080 --static /some/directory
```

It serves a static directory (content types by extension), a JSON API
(`/api/hello/:name`, `POST /api/echo`), a WebSocket echo at `/ws`, and a page
at `/assets` whose CSS/JS are pushed when HTTP/2 is enabled. `--help` lists
every option.

## API

Everything lives in module `ijr::web`. Function names are listed with the
one-line description from `web.ijr`.

### Types

- `Server` - the listening server: `host`, `port`, `workers`, `timeout_ms`,
  `h2`, `max_streams`, `max_pushes`, `max_header_list`, `tunnel_max`, `cert`,
  `key`, `verify_client`, `ca`, `router`, `requests`, `running`, `listen_fd`.
- `Router` - `routes`, `ws_routes`, `push_triggers`/`push_paths`, `before`.
- `HttpRequest` - `ok`, `method`, `path`, `query`, `version`, `keep_alive`,
  `header_names`/`header_values`, `body`, `protocol` (extended CONNECT),
  `param_names`/`param_values`.
- `HttpResponse` - `status`, `header_names`/`header_values`, `body`, `chunked`.
- `WebSocketFrame` - `opcode`, `fin`, `masked`, `payload`, plus the
  `OP_CONT`/`OP_TEXT`/`OP_BINARY`/`OP_CLOSE`/`OP_PING`/`OP_PONG` constants.
- `WebSocket` - `fd`, `open`, `pending`, `ssl`, `protocol` (negotiated
  subprotocol), `frag_opcode`, `frag_payload`.
- `Http2Frame` - `type`, `flags`, `stream`, `payload`, plus the frame type and
  flag constants (`DATA`, `HEADERS`, ..., `FLAG_END_STREAM`,
  `FLAG_END_HEADERS`, `ERR_REFUSED_STREAM`).
- `Http2Conn`, `Http2Stream`, `HpackContext` - HTTP/2 connection, stream and
  HPACK dynamic-table state.
- `Cookie`, `CookieOptions` - one cookie pair and the Set-Cookie attributes.
- `Session` - signed-cookie session state: `present`, `valid`, `cookie_name`,
  `names`/`values`.
- `MultipartPart` - one multipart part: `name`, `filename`, `content_type`,
  `content`, `header_names`/`header_values`.
- `TemplateContext` - template variables: `names`/`values` and
  `list_names`/`list_values`.
- `Route`, `WsRoute`, `AlpnSlot` - router and ALPN bookkeeping.

### Strings, bytes and encodings

- `web_starts_with` - True if s starts with prefix.
- `web_ends_with` - True if s ends with suffix.
- `web_find_from` - Index of needle in s at or after start, or -1.
- `web_find` - Index of the first occurrence of needle in s, or -1.
- `web_split` - Split s on every occurrence of sep ("a,b" -> ["a", "b"]; "" -> []).
- `web_split_ws` - Split on runs of spaces/tabs, dropping empty fields.
- `web_join` - Join an array of strings with a separator.
- `web_contains_str` - Does the array contain v?
- `web_replace` - Replace every occurrence of needle in s with repl.
- `web_trim` - Strip leading and trailing spaces, tabs and line breaks.
- `web_lower` - ASCII lowercase.
- `web_upper` - ASCII uppercase.
- `web_to_int` - Parse a decimal integer; stops at the first non-digit (0 when none).
- `web_hex_value` - Numeric value of a hex digit, or -1.
- `web_hex_to_int` - Parse a hexadecimal integer, or -1 when s is empty/invalid.
- `web_byte_at` - Byte value at index i of a string (0 when out of range).
- `web_byte_str` - One-byte string holding the byte value v.
- `web_bytes` - The bytes of s as ints 0..255.
- `web_rotl` - 32-bit left rotate for the SHA-1 rounds.
- `web_add32` - 32-bit wrapping add (hash rounds): 64-bit intermediate, keep the low word.
- `web_pad` - MD-style padding: 0x80, zeros, then the 64-bit big-endian bit length.
- `web_word` - One big-endian 32-bit word of m at off.
- `web_sha1` - SHA-1 (RFC 3174) of msg as 20 raw bytes (needed for the ws handshake).
- `web_base64_encode` - Standard base64 of a raw byte string.
- `web_huff_codes` - Huffman code per symbol (RFC 7541 Appendix B; symbol 256 is EOS).
- `web_huff_lens` - Huffman code length per symbol (RFC 7541 Appendix B).
- `web_huffman_encode` - Huffman-encode s (RFC 7541 Appendix B), padding with EOS bits.
- `web_huffman_decode` - Huffman-decode s; ok is false on a bad code, the EOS symbol or bad padding.
- `web_url_decode` - Percent-decode a URL component: %XX -> byte (with plus == true, "+" becomes a space; bad escapes are left as-is).
- `web_url_encode` - Percent-encode a URL component (unreserved RFC 3986 characters kept).

### HTTP/1.1 requests

- `web_header` - Value of a header (name is case-insensitive), or "".
- `web_response_header` - Value of a response header (name is case-insensitive), or "".
- `web_param` - Value of a route param captured by a ":name" pattern segment, or "".
- `web_query_param` - Value of a query-string field ("a=1&b=2"), or "" (percent-decoded).
- `web_content_length` - Content-Length of a request (0 when absent or invalid).
- `web_is_chunked` - True when the request body uses chunked Transfer-Encoding.
- `web_keep_alive` - Should the connection stay open after this request? HTTP/1.1 keeps it unless Connection: close; HTTP/1.0 closes unless keep-alive.
- `web_parse_request` - Parse a raw HTTP/1.1 request (request line, headers, optional body); accepts CRLF and bare LF, decodes the path, dechunks the body.
- `web_chunked_scan` - Length of a complete chunked body at the start of s (including the final chunk and trailers), or -1 while more bytes are needed.
- `web_dechunk` - Decode a chunked body (chunk extensions are ignored).
- `web_request_end` - Index one past the end of the first complete request in buf, or -1 when more bytes are needed (headers, Content-Length or chunked body).
- `web_read_request` - Read one request from fd, keeping leftover bytes in pending for the next request on the same connection; ok is false on EOF, timeout or a malformed request.

### Responses and I/O

- `web_header_set` - Set (or add) a response header.
- `web_text` - 200 with a text/plain body.
- `web_json` - 200 with an application/json body (s must already be valid JSON).
- `web_status` - Any status code with a text/plain body.
- `web_reason` - The reason phrase for a status code.
- `web_format_headers` - Status line + headers, with Content-Length and Connection defaults; a chunked response advertises Transfer-Encoding.
- `web_chunk` - One HTTP chunk (empty for an empty payload).
- `web_chunk_end` - The terminating chunk of a chunked body.
- `web_chunked` - Mark a response for chunked Transfer-Encoding framing.
- `web_format_response` - Serialize a full response (no Content-Length for chunked, 204 or 304).
- `web_format_head` - Serialize a HEAD response: the same headers as GET (real Content-Length) but no body.
- `web_send` - Write all of payload to the connection (TLS via SSL_write when ssl is set); returns the byte count.
- `web_recv_str` - Read up to n bytes from the connection (TLS via SSL_read when ssl is set); "" on EOF/error/timeout.

### Cookies, sessions, multipart, templates

- `web_parse_cookies` - Parse every Cookie request header ("a=1; b=2") into name/value pairs; surrounding quotes are stripped.
- `web_cookie` - Value of the first cookie called name, or "".
- `web_header_add` - Append a header: Set-Cookie may repeat where web_header_set would replace.
- `web_cookie_encode` - Percent-encode a cookie value (spaces, ';', ',', '=' and friends).
- `web_cookie_decode` - Decode a percent-encoded cookie value ('+' stays a plus).
- `web_cookie_header` - Serialize one Set-Cookie value with attributes.
- `web_set_cookie` - Add a Set-Cookie header with defaults (Path=/, HttpOnly, SameSite=Lax).
- `web_set_cookie_opts` - Add a Set-Cookie header with explicit options.
- `web_delete_cookie` - Expire a cookie (Max-Age=0 plus a past Expires for old clients).
- `web_constant_eq` - Constant-time string comparison (equal length, OR of the byte deltas).
- `web_xor_byte` - XOR every byte of s with b (the HMAC key padding).
- `web_hmac_sha1` - HMAC-SHA1(secret, msg) as 20 raw bytes (RFC 2104, block size 64).
- `web_base64url` - URL-safe base64 without padding (cookie-safe).
- `web_session_value` - Session cookie value: base64url(HMAC) "." url-encoded payload.
- `web_session` - Read and verify a session cookie (name defaults to "session").
- `web_session_get` - Session value for name, or "".
- `web_session_set` - Set (replace or append) a session value.
- `web_session_remove` - Remove a session value.
- `web_session_clear` - Drop every session value.
- `web_session_cookie` - Add the signed session cookie to a response (default options).
- `web_session_cookie_opts` - Add the signed session cookie with explicit options.
- `web_header_param` - A parameter of a header value ("form-data; name=\"x\"") by case-insensitive name; quoted strings with backslash escapes.
- `web_multipart_boundary` - The boundary of a multipart/form-data request, or "" when it is not one.
- `web_multipart_parse` - Parse a multipart body into parts; false on a malformed body.
- `web_multipart_parts` - Parse a request's multipart/form-data body (empty on any other request).
- `web_multipart_part` - First part with form name, or an empty part.
- `web_multipart_file` - First part with form name and a filename (a file upload), or an empty part.
- `web_template_set` - Bind a scalar template value (replace or append).
- `web_template_list` - Bind a list for {% for x in name %}.
- `web_template_get` - Scalar value of name ("" when unset); the latest binding wins.
- `web_template_items` - List named name (empty when unset).
- `web_html_escape` - HTML-escape &, <, >, " and '.
- `web_template_endfor` - Index of the {% endfor %} matching a for block, or -1; counts nested for blocks.
- `web_template_child` - A copy of ctx with name bound to item (the loop variable shadows).
- `web_render_scope` - Render {{name}} (escaped), {{{name}}} (raw) and {% for %} blocks (depth-capped at 16).
- `web_render` - Render a template with a context.
- `web_render_vars` - Render with parallel name/value arrays as the variables.
- `web_render_list` - Render a loop template once per item with name bound in each pass.

### Routing

- `web_normalize_path` - Normalize a path: "" becomes "/" and trailing slashes are dropped.
- `web_match` - Does pattern match path? :name segments capture into names/values (only committed on a full match).
- `web_route` - Register handler for METHOD + pattern ("/user/:id"); first match wins.
- `web_before` - Install a pre-handler: it runs before routing and can short-circuit by returning a response with a nonzero status (status 0 means "continue").
- `web_push_route` - When trigger matches a request path, the h2 server also promises (pushes) push_path on an even stream; only for HTTP/2 connections that allow push.
- `web_route_count` - Number of registered routes.
- `web_route_find` - Index of the route serving req (HEAD falls back to GET), or -1; fills req.param_names/param_values.
- `web_allowed` - Methods allowed on path ("*" means every route), for OPTIONS/Allow.
- `web_dispatch` - Match req against the router and run the handler (404 when none); OPTIONS without an explicit route answers with Allow.

### CONNECT tunneling

- `web_split_authority` - Split an authority ("host:port", "[::1]:port") into host and port (the default port when it is omitted). False when it is malformed.
- `web_connect_client` - Open a TCP connection to host:port (getaddrinfo + socket + connect, trying every resolved address). Returns the fd, or -1 when nothing connects.
- `web_tunnel_route` - Register a CONNECT tunnel route: a CONNECT whose authority matches pattern is proxied to that target instead of being dispatched.
- `web_tunnel_route_find` - Index of the tunnel route matching path, or -1.
- `web_tunnel` - Copy bytes both ways between two sockets until EOF, an idle timeout or max_bytes in total (a bounded proxy). The client side may be TLS. Returns the number of bytes copied.
- `web_tunnel_connect` - Serve one CONNECT by opening its authority and tunneling the connection (including any bytes already buffered in pending).

### WebSocket (RFC 6455)

- `web_is_websocket` - True when req asks for a WebSocket upgrade.
- `web_ws_accept_key` - Sec-WebSocket-Accept for a client key: base64(SHA-1(key + GUID)).
- `web_ws_offers_deflate` - True when the client offered permessage-deflate (it is never negotiated: DEFLATE is out of scope).
- `web_ws_pick_protocol` - Pick a subprotocol: the first the client offered (its preference order) that the route supports, or "" when there is no overlap.
- `web_ws_handshake` - The handshake reply: 101 on success (echoing protocol in Sec-WebSocket-Protocol when non-empty), 426 for an unsupported version, "" when the request is not an upgrade; extensions are declined.
- `web_ws_route` - Register a WebSocket handler for a path pattern.
- `web_ws_route_protocols` - As web_ws_route, with the subprotocols the route can speak.
- `web_ws_find` - Index of the ws route matching path, or -1.
- `web_ws_mask` - XOR-mask payload with a 4-byte key (WebSocket masking, both directions).
- `web_ws_payload_len` - Payload length of the first frame header, or -1 for an unsupported/overflowing 64-bit length.
- `web_ws_header_len` - Header length of the first frame (before the payload).
- `web_ws_frame_len` - Length of the first complete frame in raw, or -1 when more is needed.
- `web_ws_frame` - Build a server (unmasked) frame.
- `web_ws_client_frame` - Build a masked client frame (for tests and client code).
- `web_ws_parse` - Parse the first frame of raw (opcode -1 when incomplete).
- `web_ws_fill` - Read up to n bytes into ws.pending (one recv); false on EOF/error.
- `web_ws_read_raw` - Read one raw frame from ws (opcode -1 on close/error/timeout).
- `web_ws_read` - Read one complete application message; fragmented messages are reassembled, control frames are returned as they arrive.
- `web_ws_send` - Send a frame; false when the connection is gone.
- `web_ws_send_text` - Send a text frame.
- `web_ws_close` - Send a close frame (code 1000 by default) and close the socket.
- `web_ws_serve` - Run the ws route matching req on fd; true when it consumed the connection.
- `web_read_until` - Read from fd until marker is in pending (or EOF). False on EOF/error.
- `web_ws_url` - Parse a ws:// URL into host, port (80 by default) and path ("/" by default). False for anything that is not a ws:// URL.
- `web_ws_key` - A fresh Sec-WebSocket-Key: base64 of 16 bytes derived from the clock and the pid (a nonce, not a secret).
- `web_ws_connect` - Client-side WebSocket handshake for ws://host[:port]/path. Returns an open WebSocket (ws.open true) on success, or a closed one (fd -1) on failure.
- `web_ws_connect_protocols` - As web_ws_connect, offering protocols in Sec-WebSocket-Protocol; the server's choice lands in WebSocket.protocol.

### HTTP/2 framing

- `web_recv_exact` - Read exactly n bytes from the connection (shorter on EOF/error/timeout).
- `web_h2_frame` - One HTTP/2 frame: 9-byte header (length, type, flags, stream) + payload.
- `web_h2_frame_len` - Total length of the first frame in raw, or -1 when incomplete.
- `web_h2_parse` - Parse the first frame of raw (type -1 when incomplete).
- `web_h2_read_frame` - Read one frame from fd (type -1 on EOF/error).
- `web_h2_window` - A 4-byte WINDOW_UPDATE increment.
- `web_h2_goaway` - A GOAWAY frame (last processed stream, error code, no debug data).
- `web_h2_header_block` - The header fragment of a HEADERS/CONTINUATION frame (padding and priority fields stripped).
- `web_h2_priority_dep` - Stream dependency of a PRIORITY frame (0 when the payload is short).
- `web_h2_priority_weight` - Weight (1..256) of a PRIORITY frame (0 when the payload is short).

### HPACK

- `web_hpack_static_name` - Static table name at idx (1-based), or "".
- `web_hpack_static_value` - Static table value at idx (only the entries that carry one).
- `web_hpack_int` - HPACK integer with an n-bit prefix at pos (pos advances).
- `web_hpack_str` - HPACK string literal at pos; Huffman-coded strings are decoded, ok is false on a malformed code or padding.
- `web_hpack_ctx_name` - Name at a combined HPACK index (static 1..61, dynamic 62+), or "".
- `web_hpack_ctx_value` - Value at a combined HPACK index, or "".
- `web_hpack_ctx_find` - Combined index of an exact (name, value) pair, or 0.
- `web_hpack_evict` - Drop the oldest entry.
- `web_hpack_insert` - Insert (name, value) as the newest entry, evicting as needed.
- `web_hpack_resize` - Apply a dynamic table size update (0x20); must not exceed the limit.
- `web_hpack_set_limit` - Clamp the table to a new peer limit (encoder side): evict now, the size update goes out with the next encoded block.
- `web_hpack_fields_ctx` - Decode an HPACK block into parallel name/value arrays, updating ctx's dynamic table (indexed fields, literals, Huffman strings, size updates).
- `web_hpack_fields` - One-shot variant of web_hpack_fields_ctx with a fresh table.
- `web_hpack_decode_ctx` - Decode a request header block into req (updating ctx's table): :method and :path are mapped, :authority becomes Host, :protocol is kept, :scheme/:status are dropped; CONNECT falls back to the authority as path.
- `web_hpack_decode_ctx_size` - As web_hpack_decode_ctx, also reporting the uncompressed header list size (name + value + 32 per field) for SETTINGS_MAX_HEADER_LIST_SIZE enforcement.
- `web_hpack_decode` - One-shot variant of web_hpack_decode_ctx with a fresh table.
- `web_hpack_name_index` - Static table index of a header name, or 0.
- `web_hpack_status_index` - Static table index for a status code, or 0.
- `web_hpack_int_rest` - Continuation bytes of a prefix integer.
- `web_hpack_string` - HPACK string literal (never Huffman).
- `web_hpack_string_huff` - HPACK string literal, always Huffman-coded (H bit set).
- `web_hpack_string_best` - HPACK string literal, Huffman-coded only when that is shorter.
- `web_hpack_indexed` - Indexed header field.
- `web_hpack_literal` - Literal without indexing: static name index (0 = literal name follows); values are Huffman-coded when that is shorter.
- `web_hpack_literal_name` - Literal without indexing with a literal name.
- `web_hpack_literal_inc` - Literal with incremental indexing: name index (0 = literal name follows).
- `web_hpack_literal_inc_name` - Literal with incremental indexing and a literal name.
- `web_hpack_size_update` - Dynamic table size update.
- `web_hpack_encode_response_ctx` - HPACK-encode a response with the dynamic table ctx: :status, then each header as an index reference when seen before, otherwise a literal with incremental indexing (so repeats compress).
- `web_hpack_encode_response` - One-shot variant of web_hpack_encode_response_ctx with a fresh table.

### HTTP/2 connection

- `web_h2_request` - Decode a HEADERS block into an h2 request.
- `web_h2_respond` - Send response headers (END_STREAM when head or no body) and return the body bytes still to send (flow-controlled by the caller).
- `web_h2_find` - Index of a stream id in the connection, or -1.
- `web_h2_stream` - Stream index, creating the stream when absent.
- `web_h2_peer_streams` - Number of peer-initiated (odd) streams still open, for MAX_CONCURRENT_STREAMS.
- `web_h2_push_streams` - Number of server-pushed (even) streams still open, for the peer's SETTINGS_MAX_CONCURRENT_STREAMS (it limits streams the server initiates).
- `web_h2_credit` - Account n received DATA bytes against the connection and stream receive windows (RFC 9113 section 6.9); WINDOW_UPDATE is sent below half.
- `web_h2_finish_headers` - Finish a buffered header block: decode it (HPACK state is connection-wide, so even a refused stream must be decoded) and either dispatch the request or refuse the stream with RST_STREAM REFUSED_STREAM.
- `web_h2_apply_headers` - Decode the stream's buffered header block: request headers the first time, trailers (appended to the request) afterwards.
- `web_h2_flush` - Send queued response DATA for one stream while both windows (and the peer's MAX_FRAME_SIZE) allow it.
- `web_h2_priority_of` - Effective priority: the stream's weight plus its ancestors' (dependency tree, cycle-safe through the depth limit).
- `web_h2_pick` - Index of the next ready stream by weighted round robin over the dependency tree, or -1.
- `web_h2_drain` - Send every ready stream in priority order.
- `web_h2_apply_priority` - Record priority info from a PRIORITY frame or a HEADERS priority field.
- `web_h2_send_response` - Send a prepared response on stream idx: headers now, body by flow control.
- `web_hpack_encode_push` - HPACK-encode the request headers of a pushed response (:method GET, :scheme http, :path, :authority) - static and plain literals only, so the peer's dynamic table stays in sync.
- `web_h2_push` - Promise and serve path on a new even stream; false when push is disabled or a limit (budget, peer streams, depth 8) is reached.
- `web_h2_serve_stream` - Dispatch a finished request, push its companion routes, send its response.
- `web_has_data` - True when fd has more bytes immediately available (batch frames before draining, so priority order decides within a burst).
- `web_h2_step` - Handle one frame; false when the connection is done (EOF, GOAWAY, stop).
- `web_handle_h2` - Serve one h2c (prior-knowledge) connection: preface, SETTINGS, then multiplexed HEADERS/DATA/CONTINUATION streams until GOAWAY, EOF or timeout.

### TLS

- `web_tls_ctx` - Create a server TLS context from PEM certificate/key files (null on error).
- `AlpnSelect` - ALPN select callback (OpenSSL C ABI); prefers h2 when the server can serve it, else http/1.1.
- `web_alpn_selected` - The ALPN protocol negotiated on this TLS connection ("h2", "http/1.1" or ""), read per connection.
- `web_tls_accept` - Wrap a connection fd in a TLS session (SSL_accept); null on handshake error.

### Server lifecycle

- `web_sockaddr` - An IPv4 sockaddr for host:port.
- `web_bind` - Bind and listen on s->host:s->port; 0 on success, a negative error code otherwise (the socket is closed on failure).
- `web_close` - Close the listening socket (and the TLS context).
- `web_handle` - Serve one connection: read requests until close/timeout, keep-alive aware.
- `web_accept_loop` - One accept loop: serve connections until web_stop clears the flag.
- `web_run` - Accept and serve until web_stop clears the running flag (run it in a $thread); workers > 1 runs that many accept loops on the shared socket.
- `web_run_n` - Serve at most n connections, then return (handy for tests).
- `web_stop` - Ask web_run to stop: clears the flag, then wakes every accept() with a throwaway connection to the listening port (each is closed on accept).

## Limits

- TLS is OpenSSL-based (link `-lssl -lcrypto`) and needs `Server.cert`/`key`.
  Client certificates are checked against `Server.ca` only (no system trust
  store). ALPN is read per connection from its SSL object, so concurrent
  handshakes are safe. HTTP/2 without ALPN needs `Server.h2` - there is no
  `Upgrade: h2c` dance.
- HTTP/2 is minimal: MAX_CONCURRENT_STREAMS is enforced for peer streams and
  the peer's value caps pushed streams, the peer's MAX_FRAME_SIZE caps
  outgoing DATA frames, but sending is weighted round robin over the priority
  tree and pushes are capped (`Server.max_pushes` per connection, 8 levels
  deep). The receive window uses the default 65535-byte size (no
  SETTINGS_INITIAL_WINDOW_SIZE of our own). HPACK keeps a dynamic table per
  direction with eviction and size updates; flow control uses the default
  windows plus WINDOW_UPDATE (SETTINGS_INITIAL_WINDOW_SIZE is honoured).
  MAX_HEADER_LIST_SIZE is advertised and enforced (431 when exceeded) and
  the stream state machine rejects frames on half-closed/closed/idle
  streams, but it is not a byte-exact model of every RFC 9113 transition.
  CONNECT is routed by its :authority; a `web_tunnel_route` proxies it over
  HTTP/1.1 (h2 CONNECT is routed like a request), and extended CONNECT
  (:protocol) is answered 501.
- Requests may be chunked; responses are Content-Length framed unless marked
  with `web_chunked`.
- Pipelined requests are buffered per connection; the buffer is capped at
  1 MiB.
- Path and query values are percent-decoded (`web_url_decode`), but `:params`
  capture whole decoded segments, so an encoded "/" (%2F) becomes a separator
  after decoding.
- Header values are not parsed; bodies are read only up to their framing.
- WebSocket: text/binary/close/ping/pong frames; fragmented messages are
  reassembled (continuation frames, control frames interleave), and
  subprotocols are negotiated. There is no extension support:
  permessage-deflate is declined by the handshake (compression is out of
  scope, no RSV1 frames are produced or decoded). `web_ws_connect` speaks
  plain `ws://` only (no `wss://`).
- One connection at a time per worker thread; workers share the listen
  socket. Server functions take `Server*` so a `$thread` shares the state.
