"""Adversarial declaration checks. Source mutations exist only in memory."""
from pathlib import Path
from unittest.mock import patch
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import lua_api

lua_api.declare()
native = lua_api.SRC / "ScriptEngine.cpp"
read = Path.read_text
source = read(native, encoding="utf8")
cases = [
    ('environment["Game"]', 'environment["Audio"]', "duplicate global binding"),
    ('"is_action_down"', '"was_action_pressed"', "duplicate registration"),
    ('"is_action_down", [this](const std::string& name)', '"is_action_down", [this](int name)', "Input.is_action_down"),
    ('api.play=function(state,restart)', 'api.play=function(state)', "Animation.play"),
    ('registerMethod(gameApi, ', 'gameApi.set_function(', "unguarded binding"),
]
for original, replacement, expected in cases:
    modified = source.replace(original, replacement)
    if modified == source:
        raise ValueError("missing test anchor " + original)

    def read_variant(path, *args, **kwargs):
        return modified if path == native else read(path, *args, **kwargs)

    with patch.object(Path, "read_text", read_variant):
        try:
            lua_api.audit_bindings()
        except ValueError as error:
            if expected not in str(error):
                raise
        else:
            raise ValueError("missed " + expected)
print("Rejected", len(cases), "invalid binding variants")
