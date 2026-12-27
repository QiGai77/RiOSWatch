import unittest
from gateway.connectors.authorize import main
from gateway.connectors.registry import ConnectorRegistry
from gateway.connectors.transport import ConnectorError

class OwnerAuthorizationTests(unittest.TestCase):
    def test_owner_selected_services_only(self):
        requested = []
        launches = []
        def google(path, service):
            requested.append((path, service))
            return "google-test-" + service + "-12345678901234567890"
        def launch(argv, env):
            launches.append((argv, env))
            return 0
        status = main(["--github", "--google-client", "/private/client.json", "--google", "gmail",
                       "--", "--workspace", "/sample", "--agent-engine", "pi"],
                      google_token=google, prompt=lambda _: "github-test-123456789012345", launch=launch)
        self.assertEqual(status, 0)
        self.assertEqual(requested, [("/private/client.json", "gmail")])
        argv, env = launches[0]
        self.assertIn("--connectors", argv)
        self.assertNotIn(env["RIO_CONNECT_GITHUB_TOKEN"], argv)
        self.assertNotIn(env["RIO_CONNECT_GMAIL_TOKEN"], argv)
        self.assertNotIn("RIO_CONNECT_DRIVE_TOKEN", env)
        self.assertNotIn("RIO_CONNECT_CALENDAR_TOKEN", env)

    def test_401_requires_reauthorization(self):
        class Expired:
            calls = 0
            def get(self, *args):
                self.calls += 1
                raise ConnectorError(401, "connector_reauth_required")
        provider = Expired()
        registry = ConnectorRegistry({"gmail":"fake-token-12345678901234567"}, transport=provider)
        self.assertEqual(registry.status()["gmail"]["connection_state"], "unverified")
        for _ in range(2):
            with self.assertRaises(ConnectorError):
                registry.dispatch("gmail.search", {"target":"all"})
        self.assertEqual(provider.calls, 1)
        self.assertEqual(registry.status()["gmail"]["connection_state"], "reauthorize_required")
