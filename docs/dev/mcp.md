# MCP and resident tools

The tools section controls resident libagent functions.

- discover_tools is always available when discoverable tools exist.
- history_search, shell and screenshot each have an enabled setting.
- deepseek_search and deepseek_fetch each have an enabled setting.
- mcp.pinned_tools controls permanent MCP tool exposure.

A local DeepSeek configuration can use an api_key directly:

    "tools": {
      "deepseek_search": {
        "enabled": true,
        "api_key": "your-deepseek-key",
        "count": 5
      },
      "deepseek_fetch": {
        "enabled": true
      }
    }

Shared deployments can use api_key_env instead. Do not set api_key and api_key_env in the same DeepSeek tool configuration. The endpoint defaults to https://api.deepseek.com.

The DeepSeek search tool sends queries to the Search API with page content disabled. Use deepseek_fetch for a selected URL. Fetched content is bounded before it is returned to the model.

MCP pinning belongs under the mcp section:

    "mcp": {
      "enabled": true,
      "pinned_tools": ["calendar_list"],
      "servers": {}
    }

Pinned MCP tools keep their full schemas in model requests and survive /clear. Unpinned MCP tools remain available through discover_tools and dynamic retention.
