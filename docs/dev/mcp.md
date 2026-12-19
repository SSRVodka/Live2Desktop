# MCP transports

The mcp.servers map accepts one transport per server.

Example fields

- streamable_http uses url and may use auth_token_env.
- stdio uses command and may use args and env.
- sse remains available for legacy HTTP plus SSE servers.
- exclude_tools removes selected tools from registration.

Streamable HTTP sends one JSON-RPC message per POST and accepts either a JSON response or an SSE response. A server may omit Mcp-Session-Id for stateless operation. When a server returns that header, the client sends it on later requests.

The URL is the complete MCP endpoint. Plain HTTP is accepted for localhost, 127.0.0.1 and [::1]. HTTPS is required for other hosts. Bearer credentials are read from auth_token_env.

Stdio remains the default for command-based entries.
