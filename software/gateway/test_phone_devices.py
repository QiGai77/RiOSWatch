"""Real localhost HTTP plus P-256 proof tests; Android hardware remains unverified."""
import base64
import hashlib
import tempfile
import threading
import unittest

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

from gateway.phone_devices import PhoneDevices, scope, scope_json, CHALLENGE_TTL, BINDING_TTL
from gateway.phone_link import install, PhoneLink
from gateway.rio_gateway import serve, APIError
from gateway import test_phone_link


class DeviceHTTP(unittest.TestCase):
    req = test_phone_link.PhoneTests.req
    pair = test_phone_link.PhoneTests.pair
    event = test_phone_link.PhoneTests.event

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.owner = "o"*43
        self.setup = "s"*43
        self.start()
        self.key = ec.generate_private_key(ec.SECP256R1())
        raw = self.key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
        self.id = hashlib.sha256(raw).hexdigest()
        self.pub = base64.b64encode(raw).decode()
        self.requested = self.pair()

    def start(self):
        self.s = serve(self.tmp.name, self.owner, port=0)
        self.link = install(self.s, self.setup, trusted_devices=True)
        self.t = threading.Thread(target=self.s.serve_forever, daemon=True)
        self.t.start()
        self.epoch = self.s.gateway.epoch

    def close(self):
        self.s.shutdown()
        self.s.server_close()
        self.t.join()

    def tearDown(self):
        self.close()
        self.tmp.cleanup()

    def enroll(self, confirm=True):
        status, reply = self.req("/v1/phone/devices/enroll", {"name":"test fixture","public_key":self.pub}, "phone")
        self.assertEqual(status, 200, reply)
        self.assertEqual(reply["device_id"], self.id)
        self.assertEqual(reply["state"], "pending")
        if confirm:
            self.assertEqual(self.req("/v1/phone/watch/devices/confirm", {"device_id":self.id,"confirm":True})[0], 200)
        return reply

    def challenge(self, purpose="resume", requested=None):
        request = requested or self.requested
        status, reply = self.req("/v1/phone/devices/challenge", {"purpose":purpose,"scope":request}, self.id)
        self.assertEqual(status, 200, reply)
        rh = hashlib.sha256(scope_json(scope(request)).encode()).hexdigest()
        sh = hashlib.sha256(scope_json(reply["scope"]).encode()).hexdigest()
        message = "\n".join(("RIO-PHONE-DEVICE-1", reply["gateway_id"], self.id, purpose, reply["challenge_id"], reply["nonce"], rh, sh))
        signature = self.key.sign(message.encode(), ec.ECDSA(hashes.SHA256()))
        proof = {"challenge_id":reply["challenge_id"],"signature":base64.b64encode(signature).decode()}
        return reply, proof

    def test_owner_confirmation_restart_scope_and_replay(self):
        r = self.enroll(False)
        self.assertEqual(self.req("/v1/phone/devices/challenge", {"purpose":"resume","scope":self.requested}, self.id)[0], 403)
        self.assertEqual(self.req("/v1/phone/watch/devices/confirm", {"device_id":self.id,"confirm":True}, "phone")[0], 401)
        self.assertEqual(self.req("/v1/phone/watch/devices/confirm", {"device_id":self.id,"confirm":False})[0], 403)
        self.assertEqual(self.req("/v1/phone/watch/devices/confirm", {"device_id":self.id,"confirm":True})[0], 200)
        old_token, old_session = self.phone, self.sid
        self.close()
        self.start()
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 401)
        expanded = dict(self.requested, packages=["org.owner.notes","org.other.app"], media_details=True, renewable=True)
        reply, proof = self.challenge(requested=expanded)
        self.assertEqual(reply["gateway_id"], r["gateway_id"])
        self.assertEqual(reply["scope"], scope(self.requested))
        status, resumed = self.req("/v1/phone/devices/resume", proof, self.id)
        self.assertEqual(status, 200, resumed)
        self.assertNotEqual(resumed["token"], old_token)
        self.assertNotEqual(resumed["session"], old_session)
        self.assertEqual(self.req("/v1/phone/devices/resume", proof, self.id)[0], 403)
        self.phone,self.sid = resumed["token"],resumed["session"]
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 200)
        self.assertEqual(self.req("/v1/phone/watch/devices/revoke", {"device_id":self.id})[0], 200)
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 401)

    def test_pause_retains_binding_remove_revokes_active_session(self):
        self.enroll()
        self.assertEqual(self.req("/v1/phone/close", {}, "phone")[0], 200)
        _, proof = self.challenge()
        code, reply = self.req("/v1/phone/devices/resume", proof, self.id)
        self.assertEqual(code, 200, reply)
        self.phone,self.sid = reply["token"],reply["session"]
        _, removal = self.challenge("remove")
        self.assertEqual(self.req("/v1/phone/devices/resume", removal, self.id)[0], 403)
        _, removal = self.challenge("remove")
        self.assertEqual(self.req("/v1/phone/devices/remove", removal, self.id)[0], 200)
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 401)
        self.assertEqual(self.req("/v1/phone/devices/challenge", {"purpose":"resume","scope":self.requested}, self.id)[0], 403)

    def test_one_binding_no_replacement_or_cross_device_proof(self):
        self.enroll()
        other = ec.generate_private_key(ec.SECP256R1()).public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
        self.assertEqual(self.req("/v1/phone/devices/enroll", {"name":"other","public_key":base64.b64encode(other).decode()}, "phone")[0], 409)
        _, proof = self.challenge()
        self.assertEqual(self.req("/v1/phone/devices/resume", proof, "f"*64)[0], 409)
        wrong = dict(proof, signature=base64.b64encode(b"bad").decode())
        self.assertEqual(self.req("/v1/phone/devices/resume", wrong, self.id)[0], 403)
        self.assertEqual(self.req("/v1/phone/devices/resume", proof, self.id)[0], 403)

    def test_pending_binding_can_be_removed_without_owner_approval(self):
        self.enroll(False)
        _, proof = self.challenge("remove")
        self.assertEqual(self.req("/v1/phone/devices/remove", proof, self.id)[0], 200)
        self.assertEqual(self.req("/v1/phone/watch/devices/confirm", {"device_id":self.id,"confirm":True})[0], 403)
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 401)

    def test_stale_challenge_and_binding_expiry(self):
        self.enroll()
        self.link.devices.clock=lambda:1000
        _, proof = self.challenge()
        self.link.devices.clock=lambda:1000+CHALLENGE_TTL
        self.assertEqual(self.req("/v1/phone/devices/resume", proof, self.id)[0], 403)
        existing = self.link.devices.wall()
        self.link.devices.wall=lambda:existing+BINDING_TTL
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 401)

    def test_binding_cannot_displace_an_unrelated_temporary_session(self):
        self.enroll()
        self.assertEqual(self.req("/v1/phone/close", {}, "phone")[0], 200)
        status, setup = self.req("/v1/phone/watch/pair-code", {})
        self.assertEqual(status, 200)
        self.setup = setup["pair_token"]
        self.pair()
        _, proof = self.challenge()
        self.assertEqual(self.req("/v1/phone/devices/resume", proof, self.id)[0], 409)
        self.assertEqual(self.event({"kind":"heartbeat"})[0], 200)

    def test_disabled_legacy_pair_no_binding_routes(self):
        link=PhoneLink("s"*43)
        r=link.pair("s"*43,self.requested)
        self.assertNotIn("binding_version",r)
        with self.assertRaises(APIError) as ex:
            link.list_devices()
        self.assertEqual(ex.exception.status,404)


if __name__ == "__main__":
    unittest.main()
