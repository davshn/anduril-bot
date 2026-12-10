import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
SCRIPT = SERVER / "notes-sync.sh"
CAN_RUN = shutil.which("git") and shutil.which("sh") and os.name == "posix"


def git(*args, cwd=None):
    return subprocess.run(["git", *args], cwd=cwd, check=True, capture_output=True, text=True).stdout


@unittest.skipUnless(CAN_RUN, "needs git and a POSIX shell")
class NotesSyncTest(unittest.TestCase):
    def setUp(self):
        self.base = Path(tempfile.mkdtemp())
        self.remote = self.base / "remote.git"
        self.notes = self.base / "notes"
        self.owner = self.base / "owner"
        self.key = self.base / "notes-key"
        self.key.write_text("not a real key\n")
        self.notes.mkdir()
        git("init", "--quiet", "--bare", "--initial-branch=main", str(self.remote))
        self.env = {
            "PATH": os.environ["PATH"],
            "HOME": str(self.base),
            "GIT_CONFIG_GLOBAL": str(self.base / "gitconfig"),
            "GIT_CONFIG_NOSYSTEM": "1",
            "NOTES_REPO": str(self.remote),
            "NOTES_DIR": str(self.notes),
            "NOTES_KEY": str(self.key),
            "NOTES_SYNC_ONCE": "1",
        }

    def tearDown(self):
        shutil.rmtree(self.base)

    def sync(self, **overrides):
        env = {**self.env, **overrides}
        env = {name: value for name, value in env.items() if value is not None}
        return subprocess.run(["sh", str(SCRIPT)], env=env, capture_output=True, text=True, timeout=60)

    def owner_clone(self):
        if not self.owner.exists():
            git("clone", "--quiet", str(self.remote), str(self.owner))
            git("config", "user.name", "Owner", cwd=self.owner)
            git("config", "user.email", "owner@example.com", cwd=self.owner)
        else:
            git("pull", "--quiet", "--rebase", "origin", "main", cwd=self.owner)

    def owner_writes(self, relative, text):
        self.owner_clone()
        path = self.owner / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        git("add", "-A", cwd=self.owner)
        git("commit", "--quiet", "-m", "owner", cwd=self.owner)
        git("push", "--quiet", "origin", "HEAD:main", cwd=self.owner)

    def anduril_writes(self, relative, text):
        path = self.notes / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def remote_file(self, relative):
        return git("--git-dir", str(self.remote), "show", f"main:{relative}")

    def remote_files(self):
        return sorted(git("--git-dir", str(self.remote), "ls-tree", "-r", "--name-only", "main").splitlines())

    def test_without_a_repository_address_it_stops_and_says_so(self):
        result = self.sync(NOTES_REPO=None)

        self.assertEqual(result.returncode, 1)
        self.assertIn("NOTES_REPO is empty", result.stderr)

    def test_without_a_deploy_key_it_stops_and_says_so(self):
        self.key.unlink()

        result = self.sync()

        self.assertEqual(result.returncode, 1)
        self.assertIn("no deploy key", result.stderr)

    def test_files_in_a_folder_that_is_not_a_repository_are_left_alone(self):
        self.anduril_writes("Anduril/Robot.md", "x\n")

        result = self.sync()

        self.assertEqual(result.returncode, 1)
        self.assertIn("is not a repository", result.stderr)
        self.assertEqual((self.notes / "Anduril" / "Robot.md").read_text(), "x\n")

    def test_an_empty_repository_is_cloned_and_anduril_notes_are_pushed(self):
        self.assertEqual(self.sync().returncode, 0)
        self.anduril_writes("Anduril/Robot.md", "# Robot\n\n- 2026-12-10: Usa un ESP32.\n")

        result = self.sync()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.remote_file("Anduril/Robot.md"), "# Robot\n\n- 2026-12-10: Usa un ESP32.\n")
        self.assertIn("Author: Anduril", git("--git-dir", str(self.remote), "log", "-1", "main"))

    def test_the_owner_changes_arrive_and_anduril_lines_still_go_out(self):
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nMis notas.\n")
        self.assertEqual(self.sync().returncode, 0)
        self.owner_writes("Diario.md", "Hoy.\n")
        self.anduril_writes("Anduril/Cocina.md", "# Cocina\n")

        result = self.sync()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.notes / "Diario.md").read_text(), "Hoy.\n")
        self.assertEqual(self.remote_files(), ["Anduril/Cocina.md", "Anduril/Robot.md", "Diario.md"])

    def test_a_clash_keeps_the_owner_version_and_saves_anduril_as_a_copy(self):
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n")
        self.assertEqual(self.sync().returncode, 0)
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nlinea cambiada por el dueño\n")
        self.anduril_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n- 2026-12-10: Nueva.\n")

        result = self.sync()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.remote_file("Anduril/Robot.md"), "# Robot\n\nlinea cambiada por el dueño\n")
        copies = [name for name in self.remote_files() if "(conflicto Anduril " in name]
        self.assertEqual(len(copies), 1)
        self.assertRegex(copies[0], r"^Anduril/Robot \(conflicto Anduril \d{4}-\d{2}-\d{2} \d{4}\)\.md$")
        self.assertIn("- 2026-12-10: Nueva.", self.remote_file(copies[0]))
        self.assertEqual(git("status", "--porcelain", cwd=self.notes), "")

    def test_a_note_the_owner_deleted_stays_deleted_and_anduril_lines_go_to_a_copy(self):
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n")
        self.assertEqual(self.sync().returncode, 0)
        self.owner_clone()
        git("rm", "--quiet", "Anduril/Robot.md", cwd=self.owner)
        git("commit", "--quiet", "-m", "owner deletes", cwd=self.owner)
        git("push", "--quiet", "origin", "HEAD:main", cwd=self.owner)
        self.anduril_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n- 2026-12-10: Nueva.\n")

        result = self.sync()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("Anduril/Robot.md", self.remote_files())
        copies = [name for name in self.remote_files() if "(conflicto Anduril " in name]
        self.assertEqual(len(copies), 1)
        self.assertIn("- 2026-12-10: Nueva.", self.remote_file(copies[0]))

    def test_the_sync_waits_for_a_note_being_written_and_never_takes_it_half_done(self):
        import fcntl

        self.assertEqual(self.sync().returncode, 0)
        self.anduril_writes("Anduril/Robot.md", "# Robot\n")
        with open(self.notes / ".git" / "anduril-notes.lock", "w") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            result = self.sync(NOTES_LOCK_WAIT="1")

        self.assertEqual(result.returncode, 1)
        self.assertIn("notes are busy", result.stderr)
        self.assertEqual(git("--git-dir", str(self.remote), "branch", "--list"), "")
        self.assertEqual(self.sync().returncode, 0)
        self.assertEqual(self.remote_files(), ["Anduril/Robot.md"])

    def test_a_deploy_key_path_that_is_a_folder_is_explained(self):
        self.key.unlink()
        self.key.mkdir()

        result = self.sync()

        self.assertEqual(result.returncode, 1)
        self.assertIn("is a folder", result.stderr)

    def test_a_clash_in_one_note_leaves_anduril_other_notes_in_place(self):
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n")
        self.owner_writes("Anduril/Cocina.md", "# Cocina\n")
        self.assertEqual(self.sync().returncode, 0)
        self.owner_writes("Anduril/Robot.md", "# Robot\n\nlinea cambiada por el dueño\n")
        self.anduril_writes("Anduril/Robot.md", "# Robot\n\nlinea del dueño\n- 2026-12-10: Nueva.\n")
        self.anduril_writes("Anduril/Cocina.md", "# Cocina\n- 2026-12-10: Arepas.\n")
        self.anduril_writes("Anduril/Viajes.md", "# Viajes\n")

        result = self.sync()

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.remote_file("Anduril/Cocina.md"), "# Cocina\n- 2026-12-10: Arepas.\n")
        self.assertEqual(self.remote_file("Anduril/Viajes.md"), "# Viajes\n")
        copies = [name for name in self.remote_files() if "(conflicto Anduril " in name]
        self.assertEqual(len(copies), 1)
        self.assertTrue(copies[0].startswith("Anduril/Robot ("))


class NotesSyncImageTest(unittest.TestCase):
    def test_github_host_keys_are_pinned(self):
        known_hosts = (SERVER / "notes-sync.known_hosts").read_text(encoding="utf-8")
        self.assertIn(
            "github.com ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl",
            known_hosts,
        )

    def test_the_image_has_git_ssh_and_the_script(self):
        dockerfile = (SERVER / "notes-sync.Dockerfile").read_text(encoding="utf-8")
        self.assertRegex(dockerfile, r"(?m)^FROM alpine:\d+\.\d+$")
        self.assertIn("git openssh-client", dockerfile)
        self.assertIn("COPY notes-sync.sh /usr/local/bin/notes-sync", dockerfile)
        self.assertIn("COPY notes-sync.known_hosts /etc/notes-sync/known_hosts", dockerfile)

    def test_secrets_and_notes_stay_out_of_git(self):
        ignored = (SERVER / ".gitignore").read_text(encoding="utf-8").splitlines()
        for entry in (".env", "notes/", "notes-key", "notes-key.pub"):
            with self.subTest(entry=entry):
                self.assertIn(entry, ignored)


class ComposeTest(unittest.TestCase):
    def setUp(self):
        self.compose = (SERVER / "docker-compose.yml").read_text(encoding="utf-8")
        self.sync_service = self.compose.split("  notes-sync:\n", 1)[1].split("\n\n", 1)[0]
        self.voice_service = self.compose.split("  xiaozhi-esp32-server:\n", 1)[1].split("\n\n", 1)[0]

    def test_the_sync_runs_only_when_the_notes_profile_is_on(self):
        self.assertIn('    profiles: ["notes"]', self.sync_service)
        self.assertIn("      NOTES_REPO: ${NOTES_REPO:-}", self.sync_service)

    def test_only_the_sync_sees_the_deploy_key(self):
        self.assertIn("      - ./notes-key:/run/secrets/notes-key:ro", self.sync_service)
        self.assertIn("      - ./notes:/notes", self.sync_service)
        self.assertNotIn("notes-key", self.voice_service)

    def test_the_voice_server_gets_the_notes_and_the_new_providers(self):
        for mount in (
            "      - ./notes:/opt/xiaozhi-esp32-server/notes",
            "      - ./providers/notes/notes.py:/opt/xiaozhi-esp32-server/plugins_func/functions/notes.py:ro",
            "      - ./providers/memory/mem_profile.py:/opt/xiaozhi-esp32-server/core/providers/memory/mem_profile/mem_profile.py:ro",
        ):
            with self.subTest(mount=mount):
                self.assertIn(mount, self.voice_service)


if __name__ == "__main__":
    unittest.main()
