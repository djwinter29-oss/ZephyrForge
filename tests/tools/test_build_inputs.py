"""Release input checks against real Git trees and controlled SDK archives."""

import hashlib
import base64
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("build_inputs", ROOT / "tools/firmware/build-inputs.py")
INPUTS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(INPUTS)


class BuildInputsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.path = Path(temporary.name)
        self.command("init", "-q")
        self.command("config", "user.email", "fixture@example.invalid")
        self.command("config", "user.name", "Fixture")
        (self.path / "source.c").write_text("original\n")
        (self.path / ".gitignore").write_text("ignored.c\n__pycache__/\nzephyr/blobs/\n")
        self.command("add", ".")
        self.command("commit", "-qm", "fixture")
        self.revision = self.command("rev-parse", "HEAD").strip()

    def command(self, *args):
        return subprocess.check_output(["git", "-C", str(self.path), *args], text=True)

    def capture(self, patches=()):
        return INPUTS.dependency(self.path, "fixture", self.revision, patches)

    def test_approved_patch_passes_but_extra_edits_and_missing_patch_fail(self):
        (self.path / "source.c").write_text("approved\n")
        patch = self.path.parent / (self.path.name + ".patch")
        self.addCleanup(patch.unlink, missing_ok=True)
        patch.write_text(self.command("diff", "--binary"))
        self.assertEqual(self.capture([patch])["issues"], [])
        (self.path / "source.c").write_text("extra\n")
        self.assertTrue(self.capture([patch])["issues"])
        (self.path / "source.c").write_text("original\n")
        self.assertTrue(self.capture([patch])["issues"])

    def test_modified_dependency_fails_while_manifest_checkout_remains_clean(self):
        manifest = self.path / "manifest"
        manifest.mkdir()
        subprocess.run(["git", "init", "-q", str(manifest)], check=True)
        self.assertEqual(subprocess.check_output(["git", "-C", str(manifest), "status", "--porcelain"]), b"")
        (self.path / "source.c").write_text("modified\n")
        self.assertIn("source differs", self.capture()["issues"][0])
        self.assertEqual(subprocess.check_output(["git", "-C", str(manifest), "status", "--porcelain"]), b"")

    def test_untracked_and_ignored_inputs_fail_but_generated_python_cache_is_allowed(self):
        (self.path / "new.h").write_text("untracked\n")
        (self.path / "ignored.c").write_text("ignored source\n")
        issues = self.capture()["issues"]
        self.assertTrue(any("untracked input new.h" in issue for issue in issues))
        self.assertTrue(any("undeclared ignored input ignored.c" in issue for issue in issues))
        (self.path / "new.h").unlink()
        (self.path / "ignored.c").unlink()
        cache = self.path / "__pycache__"
        cache.mkdir()
        (cache / "source.pyc").write_bytes(b"cache")
        self.assertEqual(self.capture()["issues"], [])

    def test_wrong_dependency_commit_is_rejected(self):
        (self.path / "source.c").write_text("new commit\n")
        self.command("add", "source.c")
        self.command("commit", "-qm", "new")
        self.assertTrue(any("HEAD does not match" in issue for issue in self.capture()["issues"]))

    def test_declared_blob_is_hashed_and_corruption_is_rejected(self):
        metadata = self.path / "zephyr/module.yml"
        metadata.parent.mkdir()
        value = hashlib.sha256(b"blob").hexdigest()
        metadata.write_text(f'blobs:\n- path: radio.bin\n  sha256: {value}\n  license-path: LICENSE\n')
        self.command("add", "zephyr/module.yml")
        self.command("commit", "-qm", "blob metadata")
        self.revision = self.command("rev-parse", "HEAD").strip()
        blob = self.path / "zephyr/blobs/radio.bin"
        blob.parent.mkdir()
        blob.write_bytes(b"blob")
        self.assertEqual(self.capture()["issues"], [])
        self.assertEqual(self.capture()["blobs"][0]["sha256"], value)
        blob.write_bytes(b"corrupt")
        self.assertTrue(any("blob checksum mismatch" in issue for issue in self.capture()["issues"]))

    def test_sdk_archive_checks_contents_permissions_and_symlink_identity(self):
        archive = self.path / "sdk.tar.xz"
        with tarfile.open(archive, "w:xz") as bundle:
            member = tarfile.TarInfo("compiler")
            member.size = 8
            member.mode = 0o755
            bundle.addfile(member, io.BytesIO(b"compiler"))
            link = tarfile.TarInfo("alias")
            link.type = tarfile.SYMTYPE
            link.linkname = "compiler"
            bundle.addfile(link)
        sdk = self.path / "sdk"
        sdk.mkdir()
        compiler = sdk / "compiler"
        compiler.write_bytes(b"compiler")
        compiler.chmod(0o755)
        (sdk / "alias").symlink_to("compiler")
        INPUTS.verify_archive(archive, sdk)
        compiler.write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "differs"):
            INPUTS.verify_archive(archive, sdk)
        compiler.write_bytes(b"compiler")
        compiler.chmod(0o644)
        with self.assertRaisesRegex(ValueError, "permission"):
            INPUTS.verify_archive(archive, sdk)
        compiler.chmod(0o755)
        (sdk / "alias").unlink()
        (sdk / "alias").symlink_to("elsewhere")
        with self.assertRaisesRegex(ValueError, "symlink"):
            INPUTS.verify_archive(archive, sdk)

    def test_sdk_archive_rejects_path_traversal_without_extracting(self):
        archive = self.path / "unsafe.tar.xz"
        with tarfile.open(archive, "w:xz") as bundle:
            member = tarfile.TarInfo("../escape")
            member.size = 1
            bundle.addfile(member, io.BytesIO(b"x"))
        with self.assertRaisesRegex(ValueError, "Unsafe"):
            INPUTS.verify_archive(archive, self.path / "sdk")
        self.assertFalse((self.path / "escape").exists())

    def test_sdk_identity_verifies_nested_gnu_and_bundled_hosttools(self):
        sdk = self.path / "sdk"
        cache = self.path / "cache"
        cache.mkdir()
        toolchain = "arm-zephyr-eabi"
        archives = {
            "zephyr-sdk-1.0.1_linux-aarch64_minimal.tar.xz": {
                "zephyr-sdk-1.0.1/cmake/config.cmake": (sdk / "cmake/config.cmake", b"config"),
                "zephyr-sdk-1.0.1/hosttools/setup.sh": (sdk / "hosttools/setup.sh", b"host tools"),
            },
            f"toolchain_gnu_linux-aarch64_{toolchain}.tar.xz": {
                f"{toolchain}/bin/gcc": (sdk / "gnu" / toolchain / "bin/gcc", b"compiler"),
            },
        }
        hashes = []
        for name, members in archives.items():
            archive = cache / name
            with tarfile.open(archive, "w:xz") as bundle:
                for relative, (destination, data) in members.items():
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    destination.write_bytes(data)
                    member = tarfile.TarInfo(relative)
                    member.size = len(data)
                    bundle.addfile(member, io.BytesIO(data))
            hashes.append(f"{INPUTS.digest(archive)}  {name}\n")
        checksums = self.path / "sdk.sha256"
        checksums.write_text("".join(hashes))
        (sdk / "hosttools/sysroots").mkdir()
        with patch.object(INPUTS.platform, "machine", return_value="aarch64"):
            identity = INPUTS.sdk_identity(sdk, toolchain, checksums, cache, True)
            self.assertTrue(identity["archives_verified"])
            self.assertEqual({entry["name"] for entry in identity["archives"]}, set(archives))
            (sdk / "hosttools/setup.sh").write_bytes(b"corrupt")
            with self.assertRaisesRegex(ValueError, "differs from verified archive"):
                INPUTS.sdk_identity(sdk, toolchain, checksums, cache, True)

    def test_tooling_lock_handles_extras_and_rejects_unlisted_packages(self):
        lock = self.path / "requirements.lock"
        lock.write_text("esp-pylib[cli,serial]==1.2.1 \\\n    --hash=sha256:fixture\n")
        distributions = [SimpleNamespace(metadata={"Name": "esp_pylib"}, version="1.2.1")]
        with patch.object(INPUTS.importlib.metadata, "distributions", return_value=distributions):
            self.assertEqual(INPUTS.tooling_issues(lock), [])
            distributions.append(SimpleNamespace(metadata={"Name": "extra"}, version="1"))
            self.assertIn("extra==1", INPUTS.tooling_issues(lock)[0])

    def test_external_ssh_public_key_content_changes_input_identity(self):
        public_key = self.path / "authorized.pem"
        output = self.path / "inputs.json"
        argv = ["build-inputs.py", "--root", str(self.path), "--workspace", str(self.path),
                "--sdk", str(self.path), "--toolchain", "fixture", "--output", str(output)]
        manifest = SimpleNamespace(Manifest=SimpleNamespace(
            from_topdir=lambda **_: SimpleNamespace(projects=[])))
        with patch.dict("sys.modules", {"west.manifest": manifest}), \
                patch.object(INPUTS, "tooling_issues", return_value=[]), \
                patch.object(INPUTS, "tooling_contents", return_value=([], [])), \
                patch.object(INPUTS, "sdk_identity", return_value={}), \
                patch.object(INPUTS.sys, "argv", argv):
            INPUTS.main()
            without_ssh = output.read_text()
            self.assertNotIn("ssh_authorized_key_sha256", json.loads(without_ssh))
            argv.extend(["--ssh-authorized-key", str(public_key)])
            for content in (b"public key one", b"public key two"):
                with self.subTest(content=content):
                    public_key.write_bytes(content)
                    INPUTS.main()
                    receipt = json.loads(output.read_text())
                    self.assertEqual(receipt["ssh_authorized_key_sha256"], hashlib.sha256(content).hexdigest())
                    self.assertNotIn(content.decode(), output.read_text())
            public_key.unlink()
            with self.assertRaises(FileNotFoundError):
                INPUTS.main()

    def test_tooling_content_rejects_changes_even_when_the_version_is_unchanged(self):
        package = self.path / "fixture.py"
        package.write_text("original")
        metadata = self.path / "fixture-1.dist-info"
        metadata.mkdir()
        (metadata / "METADATA").write_text("Name: fixture\nVersion: 1\n")
        value = base64.urlsafe_b64encode(hashlib.sha256(package.read_bytes()).digest()).rstrip(b"=").decode()
        (metadata / "RECORD").write_text(f"fixture.py,sha256={value},8\nfixture-1.dist-info/METADATA,,\n")
        distributions = list(INPUTS.importlib.metadata.distributions(path=[self.path]))
        with patch.object(INPUTS.importlib.metadata, "distributions", return_value=distributions):
            self.assertEqual(INPUTS.tooling_contents()[1], [])
            package.write_text("modified")
            self.assertIn("file changed", INPUTS.tooling_contents()[1][0])
            package.unlink()
            self.assertIn("file missing", INPUTS.tooling_contents()[1][0])


if __name__ == "__main__":
    unittest.main()
