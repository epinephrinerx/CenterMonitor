def route_reply(line: bytes) -> str:
    """Route an unchanged board reply using its byte prefix."""
    stripped = line.strip(b" \t\r\n")
    if stripped.startswith(b"cm "):
        return "bridge"
    if not stripped or stripped.startswith((b"{", b"#", b"hello sysmon")):
        return "sys"
    return "ai"
