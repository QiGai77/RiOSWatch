"""Versioned and dual-import contract of the modular gateway/Planner."""
import os
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
MODULES = ("http_utils", "providers", "http_server", "rio_gateway", "approval_fsm",
           "tool_executor", "planner_async", "pi_orchestrator", "agent_planner",
           "connect_v2", "phone_link",
           "connect_contract", "connect_artifacts", "connect_jobs",
           "phone_contract", "phone_events", "phone_http")


class ModuleBoundaries(unittest.TestCase):
    def test_compatibility_imports_have_one_identity_in_both_orders(self):
        # Fresh interpreters rule out an accidentally pre-imported alias.
        # Exercise entry through the planner first, before loading the gateway.
        for first in ("agent_planner", "gateway.agent_planner", "approval_fsm", "gateway.approval_fsm",
                      "connect_contract", "gateway.connect_jobs", "phone_events", "gateway.phone_http"):
            with self.subTest(first=first):
                code = f"""
import importlib
importlib.import_module({first!r})
for name in {MODULES!r}:
    assert importlib.import_module(name) is importlib.import_module('gateway.'+name), name
from gateway import rio_gateway, agent_planner, approval_fsm, http_utils, http_server
assert rio_gateway.APIError is http_utils.APIError
assert rio_gateway.Handler is http_server.Handler
assert agent_planner.Proposal is approval_fsm.Proposal
assert agent_planner.Planner is importlib.import_module('agent_planner').Planner
from gateway import connect_v2, connect_contract, connect_artifacts, connect_jobs, phone_link, phone_contract, phone_http
assert connect_v2.validate_direct is connect_contract.validate_direct
assert connect_v2.CONNECT_KINDS is connect_contract.CONNECT_KINDS
assert connect_v2.actual_screen is connect_artifacts.actual_screen
assert connect_v2._ConnectJobRunner is connect_jobs._ConnectJobRunner
assert phone_link.PhoneWatch is phone_http.PhoneWatch
assert phone_link.body is phone_http.body
assert phone_link.plain is phone_contract.plain
assert phone_link.CALL is phone_contract.CALL
"""
                env = dict(os.environ, PYTHONPATH=os.pathsep.join((str(ROOT), str(ROOT / "gateway"))),
                           RIO_PI_ENABLE_LIVE="0")
                run = subprocess.run([sys.executable, "-c", code], cwd=ROOT, env=env,
                                     text=True, capture_output=True, timeout=20)
                self.assertEqual(run.returncode, 0, run.stderr)

    def test_public_http_version_and_launchers(self):
        from gateway.rio_gateway import Handler
        self.assertEqual(Handler.server_version, "RiOSGateway/" + (ROOT / "VERSION").read_text().strip())
        for script in (ROOT / "rios.py", ROOT / "gateway/rio_gateway.py",
                       ROOT / "gateway/connect_v2.py", ROOT / "gateway/phone_link.py"):
            with self.subTest(script=script.name):
                run = subprocess.run([sys.executable, str(script), "--help"], cwd=ROOT,
                                     text=True, capture_output=True, timeout=15)
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertIn("--workspace", run.stdout)

    def test_pure_pairing_contracts_do_not_load_coordinators(self):
        # A direct validation call must not instantiate/import the stateful
        # Gateway, planner, transport HTTP stack or optional model provider.
        code = """
import sys
from gateway import connect_contract, phone_contract, build_profiles
assert build_profiles.validate_direct is connect_contract.validate_direct
assert connect_contract.validate_direct('workspace.list', {'path': '.'}, 'demo') == '@demo list .'
assert phone_contract.package('org.owner.notes')
for name in ('gateway.connect_v2', 'gateway.phone_link', 'gateway.rio_gateway', 'gateway.agent_planner',
             'gateway.connect_jobs', 'gateway.phone_http'):
    assert name not in sys.modules, name
"""
        run = subprocess.run([sys.executable, "-c", code], cwd=ROOT,
                             text=True, capture_output=True, timeout=20)
        self.assertEqual(run.returncode, 0, run.stderr)


    def test_every_device_route_has_a_gateway_handler(self):
        import re
        header = (ROOT / "include/rio_gateway_routes.h").read_text()
        routes = dict(re.findall(r'constexpr char (\w+)\[\] = "([^"]+)"', header))
        implementations = "\n".join((ROOT / path).read_text(encoding="utf8") for path in
            ("gateway/http_server.py", "gateway/phone_link.py", "gateway/phone_http.py", "gateway/phone_contract.py", "services/watch_services.py"))
        self.assertEqual(len(routes), 16)
        self.assertEqual(len(set(routes.values())), len(routes))
        for name, path in routes.items():
            with self.subTest(route=name):
                self.assertIn(path, implementations)
                if path.startswith("/v1/") and not path.endswith("/"):
                    self.assertRegex(implementations, r"""["']""" + re.escape(path) + r"""["']""")

    def test_domain_import_boundaries(self):
        import ast
        for module in ("approval_fsm", "lifecycle", "http_utils"):
            tree = ast.parse((ROOT / f"gateway/{module}.py").read_text(encoding="utf8"))
            for node in ast.walk(tree):
                if isinstance(node, (ast.Import, ast.ImportFrom)):
                    names = [a.name for a in node.names] + [getattr(node, "module", "") or ""]
                    for name in names:
                        self.assertFalse(set(name.split(".")) & {"http_server", "rio_gateway"},
                                         (module, name))
        for path in (ROOT / "native").glob("rio_gateway_*.cpp"):
            if path.stem in ("rio_gateway_http", "rio_gateway_snapshot", "rio_gateway_watch"):
                self.assertNotRegex(path.read_text(), r'#include\s*[<"](?:lvgl|rio_app)')

    def test_shared_watch_route_vocabulary(self):
        header = (ROOT / "include/rio_gateway_routes.h").read_text()
        for path in ("native/rio_gateway_host.cpp", "device/rtos/firmware/rio_esp_gateway.cpp"):
            source = (ROOT / path).read_text()
            self.assertIn('#include "rio_gateway_routes.h"', source)
            self.assertNotIn('"/v1/', source)
        for module in ("rio_gateway_http.cpp", "rio_gateway_snapshot.cpp", "rio_gateway_watch.cpp"):
            source = (ROOT / "native" / module).read_text()
            # These units may parse and return typed values, but cannot publish
            # app state or call UI code. All authority remains in pump()/ingress.
            self.assertNotRegex(source, r"\brio_app_\w+\s*\(")
            self.assertNotRegex(source, r"\blv_\w+\s*\(")
            self.assertNotIn('"/v1/', source)
        for route in ("/v1/actions", "/v1/plan/cancel", "/v1/snapshot",
                      "/v1/proposals/", "/v1/tasks/"):
            self.assertEqual(header.count(f'"{route}"'), 1)


if __name__ == "__main__":
    unittest.main()
