"""PHASE2B §4 table: route_reply on raw bytes (no decode)."""
import pytest

from tools.bridge import routing


@pytest.mark.parametrize("line,expected", [
    # row 1: blank -> sys
    (b"", "sys"),
    (b"\n", "sys"),
    (b"\r\n", "sys"),
    (b"   ", "sys"),
    (b"\t", "sys"),
    (b" \t\r\n", "sys"),
    # row 2: starts with '{' -> sys
    (b'{"k":"diag"}', "sys"),
    (b'{"k":"diag"}\r\n', "sys"),
    (b'  {"x":1}', "sys"),
    (b'\t{"x":1}\n', "sys"),
    (b"{", "sys"),
    # row 3: starts with '#' -> sys
    (b"# nvs aura=1051", "sys"),
    (b"# err nvs open\r\n", "sys"),
    (b"#", "sys"),
    (b"\t# indented log", "sys"),
    # row 4: starts with 'hello sysmon' -> sys
    (b"hello sysmon-esp feed2", "sys"),
    (b"hello sysmon-esp feed2\r\n", "sys"),
    (b"  hello sysmon", "sys"),
    # row 5: everything else -> ai
    (b"pong aimonitor-cyd 1", "ai"),
    (b"pong aimonitor-cyd 1\r\n", "ai"),
    (b"ok", "ai"),
    (b"ok\n", "ai"),
    (b"err json at 12", "ai"),
    (b"err too_long", "ai"),
    (b"style 1", "ai"),
    (b"rotation 3", "ai"),
    (b"hello aimonitor-cyd 1", "ai"),
    (b"hello aimonitor-cyd 1\r\n", "ai"),
    (b"hello", "ai"),                 # not 'hello sysmon'
    (b"hello sysmo", "ai"),           # prefix too short
    (b"hellosysmon", "ai"),           # needs the space
    (b"x", "ai"),
])
def test_route_reply_table(line, expected):
    assert routing.route_reply(line) == expected


def test_route_reply_strip_set_is_space_tab_cr_lf():
    # strip(b" \t\r\n") applied before looking at the first byte
    assert routing.route_reply(b" \t\r\n{\"a\":1}") == "sys"
    assert routing.route_reply(b" \t\r\n# log") == "sys"
    assert routing.route_reply(b" \t\r\nok") == "ai"
    assert routing.route_reply(b"\t\tpong aimonitor-cyd 1\t") == "ai"


@pytest.mark.parametrize("line,expected", [
    (b"\x0b{", "ai"),                # \v is NOT in b" \t\r\n" -> does not start with '{'
    (b"\x0c#", "ai"),                # \f is NOT in b" \t\r\n" -> does not start with '#'
    (b"\x0b", "ai"),                 # \v is NOT stripped to empty
    (b"\x0c", "ai"),                 # \f is NOT stripped to empty
    (b"\x0b\r\n", "ai"),             # trailing \r\n stripped, \v remains -> non-empty -> ai
    (b"HELLO sysmon", "ai"),         # case-sensitive prefix check
    (b"Hello sysmon-esp feed2", "ai"),
    (b"hello SYSMON", "ai"),
])
def test_route_reply_exact_strip_set_and_case_sensitivity(line, expected):
    assert routing.route_reply(line) == expected


@pytest.mark.parametrize("line,expected", [
    (b"\xff\xfe\xfd", "ai"),                 # invalid UTF-8, not blank / { / # / hello sysmon
    (b"\x80", "ai"),
    (b"\xc3\x28 broken", "ai"),
    (b"{\xff\xfe}", "sys"),                  # invalid UTF-8 but starts with '{'
    (b"#\xff", "sys"),
    (b"\xff\n", "ai"),
    (b"hello sysmon-\xff\xfe", "sys"),
    (b"ok \xe2\x82", "ai"),                  # truncated multibyte
    (b"\xef\xbb\xbf{\"k\":1}", "ai"),        # BOM is not stripped -> not '{'
    (b"\x00", "ai"),                         # NUL is not in the strip set
])
def test_route_reply_non_utf8_bytes(line, expected):
    assert routing.route_reply(line) == expected


def test_route_reply_returns_only_sys_or_ai():
    for line in (b"", b"x", b"{", b"#", b"\xff"):
        assert routing.route_reply(line) in ("sys", "ai")
