"""Bring a CI host's Microsoft Edge WebView2 Runtime to the engine's minimum, as
a user's Windows does by itself: Microsoft's Evergreen installer, signature
checked (update_runtime of scripts/webview-windows-tests.py). A host that has it
is left as it is. Apps with a WebView then run with one."""
import importlib.util
import json
import tempfile
from pathlib import Path

spec = importlib.util.spec_from_file_location('webview_windows_tests', Path(__file__).resolve().parent / 'webview-windows-tests.py')
webview = importlib.util.module_from_spec(spec)
spec.loader.exec_module(webview)


def current(facts):
    return webview.version_tuple(facts['best'] or '')


def main():
    facts = webview.runtime_facts()
    if not current(facts) or current(facts) < webview.MINIMUM:
        with tempfile.TemporaryDirectory() as work:
            record = webview.update_runtime(Path(work))
        print(json.dumps(record))
        facts = record['after']
    print(json.dumps({'webview2': facts['best']}))
    if not current(facts) or current(facts) < webview.MINIMUM:
        raise SystemExit('no WebView2 Runtime at the engine\'s minimum version')


if __name__ == '__main__':
    main()
