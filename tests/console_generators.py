#!/usr/bin/env python3
"""Integration tests for caramel make:* generators and config:cache / optimize commands."""
import os
import subprocess
import sys
import tempfile
import textwrap

CARAMEL = sys.argv[1]
TIMEOUT = 60


def run(args, cwd=None, check=True):
    return subprocess.run(args, capture_output=True, text=True, timeout=TIMEOUT,
                          check=check, cwd=cwd)


def create_app(tmp: str) -> str:
    """Create a fresh skeleton app and return its path."""
    app_path = os.path.join(tmp, "testapp")
    run([CARAMEL, "new", app_path])
    return app_path


def check_file(path: str, *expected_snippets):
    """Assert the file exists and contains all expected snippets."""
    assert os.path.isfile(path), f"File not found: {path}"
    content = open(path).read()
    for snip in expected_snippets:
        assert snip in content, f"Missing snippet {snip!r} in {path}"


# ---------------------------------------------------------------------------
# make:command
# ---------------------------------------------------------------------------
def test_make_command():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:command", "InspireCommand"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Console/Commands/InspireCommand.hpp")
        check_file(path,
                   "class InspireCommand",
                   "public caramel::console::Command",
                   "std::string name() const override",
                   "\"inspire\"",          # command name derived from class
                   "int handle() override",
                   "void setup(caramel::console::CommandDef &def)")
    print("PASS: make:command")


# ---------------------------------------------------------------------------
# make:command — name without "Command" suffix → class name preserved
# ---------------------------------------------------------------------------
def test_make_command_no_suffix():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:command", "Greet"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Console/Commands/Greet.hpp")
        check_file(path, "class Greet", "\"greet\"")
    print("PASS: make:command (no suffix)")


# ---------------------------------------------------------------------------
# make:controller
# ---------------------------------------------------------------------------
def test_make_controller():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:controller", "UserController"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Http/Controllers/UserController.hpp")
        check_file(path,
                   "class UserController",
                   "caramel::Response index(",
                   "#include <caramel/http.hpp>")
    print("PASS: make:controller")


# ---------------------------------------------------------------------------
# make:model
# ---------------------------------------------------------------------------
def test_make_model():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:model", "Post"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Post.hpp")
        check_file(path,
                   "class Post",
                   "caramel::db::Model<Post>",
                   "\"posts\"")
    print("PASS: make:model")


# ---------------------------------------------------------------------------
# make:model --migration
# ---------------------------------------------------------------------------
def test_make_model_migration():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:model", "Comment", "--migration"])
        assert result.returncode == 0, result.stderr
        # Model file
        check_file(os.path.join(app, "app/Comment.hpp"), "class Comment", "\"comments\"")
        # Migration file — there should be exactly one file in database/migrations/
        mig_dir = os.path.join(app, "database/migrations")
        mig_files = [f for f in os.listdir(mig_dir) if f.endswith(".hpp")]
        assert len(mig_files) == 1, f"Expected 1 migration file, got {mig_files}"
        mig_path = os.path.join(mig_dir, mig_files[0])
        check_file(mig_path,
                   "CreateCommentsTable",
                   "\"comments\"",
                   "caramel::db::Migration",
                   "void up(",
                   "void down(")
    print("PASS: make:model --migration")


# ---------------------------------------------------------------------------
# make:middleware
# ---------------------------------------------------------------------------
def test_make_middleware():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:middleware", "Authenticate"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Http/Middleware/Authenticate.hpp")
        check_file(path,
                   "struct Authenticate",
                   "caramel::Response handle(",
                   "caramel::Application::Next")
    print("PASS: make:middleware")


# ---------------------------------------------------------------------------
# Error cases: invalid name
# ---------------------------------------------------------------------------
def test_invalid_name():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        for name in ["lowercase", "123Bad", ""]:
            args = [CARAMEL, "--app", app, "make:command", name] if name else \
                   [CARAMEL, "--app", app, "make:command"]
            result = run(args, check=False)
            assert result.returncode != 0, f"Expected failure for name={name!r}"
    print("PASS: invalid name rejected")


# ---------------------------------------------------------------------------
# Error case: file already exists
# ---------------------------------------------------------------------------
def test_duplicate_file():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        run([CARAMEL, "--app", app, "make:command", "DupCmd"])
        result = run([CARAMEL, "--app", app, "make:command", "DupCmd"], check=False)
        assert result.returncode != 0, "Second make:command should fail"
    print("PASS: duplicate file rejected")


# ---------------------------------------------------------------------------
# make:job
# ---------------------------------------------------------------------------
def test_make_job():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:job", "SendWelcomeEmail"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Jobs/SendWelcomeEmail.hpp")
        check_file(path,
                   "class SendWelcomeEmail",
                   "#include <caramel/queue/queue.hpp>",
                   "void handle()")
    print("PASS: make:job")


# ---------------------------------------------------------------------------
# make:migration
# ---------------------------------------------------------------------------
def test_make_migration():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:migration", "create_posts_table"])
        assert result.returncode == 0, result.stderr
        mig_dir = os.path.join(app, "database/migrations")
        mig_files = [f for f in os.listdir(mig_dir) if f.endswith(".hpp")]
        assert len(mig_files) == 1, f"Expected 1 migration file, got {mig_files}"
        mig_path = os.path.join(mig_dir, mig_files[0])
        check_file(mig_path,
                   "class CreatePostsTable",
                   "caramel::db::Migration",
                   "void up(",
                   "void down(")
    print("PASS: make:migration")


# ---------------------------------------------------------------------------
# make:policy
# ---------------------------------------------------------------------------
def test_make_policy():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:policy", "PostPolicy"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "app/Policies/PostPolicy.hpp")
        check_file(path,
                   "class PostPolicy",
                   "#include <caramel/auth/guard.hpp>",
                   "bool view_any(",
                   "bool create(",
                   "bool update(",
                   "bool destroy(")
    print("PASS: make:policy")


# ---------------------------------------------------------------------------
# make:seeder
# ---------------------------------------------------------------------------
def test_make_seeder():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        result = run([CARAMEL, "--app", app, "make:seeder", "PostSeeder"])
        assert result.returncode == 0, result.stderr
        path = os.path.join(app, "database/seeders/PostSeeder.hpp")
        check_file(path,
                   "class PostSeeder",
                   "#include <caramel/database/factory.hpp>",
                   "void run(caramel::db::Connection &conn)")
    print("PASS: make:seeder")


# ---------------------------------------------------------------------------
# config:cache / config:clear / optimize / optimize:clear
# ---------------------------------------------------------------------------
def test_config_cache():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        # Write a config file.
        config_dir = os.path.join(app, "config")
        os.makedirs(config_dir, exist_ok=True)
        with open(os.path.join(config_dir, "app.json"), "w") as f:
            f.write('{"name":"caramel","debug":true}')
        # Run config:cache.
        result = run([CARAMEL, "--app", app, "config:cache"])
        assert result.returncode == 0, result.stderr
        cache_path = os.path.join(app, "bootstrap/cache/config.json")
        assert os.path.isfile(cache_path), "Cache file not created"
        content = open(cache_path).read()
        assert '"name"' in content and '"caramel"' in content, "Cache missing config keys"
        # Run config:clear.
        result = run([CARAMEL, "--app", app, "config:clear"])
        assert result.returncode == 0, result.stderr
        assert not os.path.isfile(cache_path), "Cache file should be removed"
    print("PASS: config:cache / config:clear")


def test_optimize():
    with tempfile.TemporaryDirectory() as tmp:
        app = create_app(tmp)
        config_dir = os.path.join(app, "config")
        os.makedirs(config_dir, exist_ok=True)
        with open(os.path.join(config_dir, "database.json"), "w") as f:
            f.write('{"driver":"sqlite"}')
        result = run([CARAMEL, "--app", app, "optimize"])
        assert result.returncode == 0, result.stderr
        cache_path = os.path.join(app, "bootstrap/cache/config.json")
        assert os.path.isfile(cache_path), "optimize should create config cache"
        result = run([CARAMEL, "--app", app, "optimize:clear"])
        assert result.returncode == 0, result.stderr
        assert not os.path.isfile(cache_path), "optimize:clear should remove caches"
    print("PASS: optimize / optimize:clear")


if __name__ == "__main__":
    test_make_command()
    test_make_command_no_suffix()
    test_make_controller()
    test_make_model()
    test_make_model_migration()
    test_make_middleware()
    test_make_job()
    test_make_migration()
    test_make_policy()
    test_make_seeder()
    test_config_cache()
    test_optimize()
    test_invalid_name()
    test_duplicate_file()
    print("All generator tests passed.")
