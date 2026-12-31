"""Runs the real program as separate processes. CTest passes its path in RINGWAY_CLI."""

import os
import random
import signal
import subprocess
import tempfile
import time
import unittest

CLI = os.environ["RINGWAY_CLI"]


class CliTest(unittest.TestCase):
    def setUp(self):
        self.name = "/rwcli-%d-%s" % (os.getpid(), self.id().rsplit("_", 1)[1])
        self.addCleanup(self.run_cli, "remove", self.name)

    def run_cli(self, *args, data=b""):
        return subprocess.run([CLI, *args], input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)

    def receiver(self):
        process = subprocess.Popen([CLI, "recv", self.name], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(process.communicate)
        self.addCleanup(process.kill)
        return process

    def pass_through(self, data):
        # To a file: with a pipe that nobody reads yet, the receiver would stop, and the sender with it.
        with tempfile.TemporaryFile() as output:
            receiver = subprocess.Popen([CLI, "recv", self.name], stdout=output, stderr=subprocess.PIPE)
            self.addCleanup(receiver.communicate)
            self.addCleanup(receiver.kill)
            sent = self.run_cli("send", self.name, data=data)
            self.assertEqual((sent.returncode, sent.stderr), (0, b""))
            _, err = receiver.communicate(timeout=60)
            self.assertEqual((receiver.returncode, err), (0, b""))
            output.seek(0)
            received = output.read()
        self.assertTrue(received == data, "%d bytes sent, %d received" % (len(data), len(received)))

    def test_random_bytes_arrive_unchanged_large(self):
        # More than the ring holds, so the sender has to wait for free slots.
        self.pass_through(random.Random(1).randbytes(5_000_000))

    def test_empty_input_ends_the_receiver_empty(self):
        self.pass_through(b"")

    def test_text_without_a_last_newline_text(self):
        self.pass_through("one\ntwo\nno newline: é".encode())

    def test_a_ring_is_gone_after_use_gone(self):
        self.pass_through(b"x")
        self.assertEqual(self.run_cli("remove", self.name).returncode, 1)

    def test_an_interrupted_receiver_removes_its_ring_signal(self):
        receiver = self.receiver()
        time.sleep(0.5)
        receiver.send_signal(signal.SIGINT)
        _, err = receiver.communicate(timeout=10)
        self.assertEqual(receiver.returncode, 1)
        self.assertIn(b"stopped before the end", err)
        self.assertEqual(self.run_cli("remove", self.name).returncode, 1)

    def test_a_killed_receiver_leaves_a_ring_that_can_be_removed_kill(self):
        receiver = self.receiver()
        time.sleep(0.5)
        receiver.kill()
        receiver.communicate()
        refused = self.run_cli("recv", self.name)
        self.assertEqual(refused.returncode, 1)
        self.assertIn(b"already exists", refused.stderr)
        self.assertIn(b"ringway remove " + self.name.encode(), refused.stderr)
        self.assertEqual(self.run_cli("remove", self.name).returncode, 0)
        self.pass_through(b"works again")

    def test_mistakes_are_explained_usage(self):
        self.assertEqual(self.run_cli().returncode, 2)
        self.assertEqual(self.run_cli("recv").returncode, 2)
        self.assertEqual(self.run_cli("fly", "/x").returncode, 2)
        self.assertEqual(self.run_cli("--help").returncode, 0)
        bad = self.run_cli("recv", "demo")
        self.assertEqual(bad.returncode, 1)
        self.assertIn(b"a name must be /", bad.stderr)


if __name__ == "__main__":
    unittest.main()
