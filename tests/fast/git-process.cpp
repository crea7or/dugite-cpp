#include "../helpers.hpp"

namespace tests {
TEST(cancel_running) {
  std::stop_source stop;
  Options opts;
  opts.signal = stop.get_token();
  opts.on_spawn = [&] { stop.request_stop(); };
  auto e = t.failure([&] { t.run(t.root, {"hash-object", "--stdin"}, opts); });
  CHECK(e.code == "ABORT_ERR" && e.cause == ErrorCause::aborted && e.killed);
}

TEST(cancel_finished) {
  std::stop_source stop;
  Options opts;
  opts.signal = stop.get_token();
  auto r = t.ok(t.root, {"--version"}, opts);
  stop.request_stop();
  check_version(r.out);
  CHECK(r.err.empty());
}

TEST(exec_version) {
  auto r = t.ok(t.root, {"--version"});
  CHECK(r.err.empty());
  check_version(r.out);
}

TEST(empty_directory) {
  auto r = t.run(t.root, {"show", "HEAD"});
  CHECK(r.exit_code == 128 && r.out.empty());
  CHECK(parse_error(r.err) == GitError::NotAGitRepository);
}

TEST(closed_input) {
  Options opts;
  opts.input = std::string(mebibyte, '\n');
  auto r = t.run(t.root, {"--trololol"}, opts);
  CHECK(r.exit_code == 129 && r.out.empty());
  CHECK(r.err.starts_with("unknown option: --trololol\nusage: git "));
}

static void check_diff(Fixture& t, const fs::path& repo) {
  write_file(repo / "new-file.md", "this is a new file");
  auto r = t.run(repo, {"diff", "--no-index", "--patch-with-raw", "-z",
                        "--", "/dev/null", "new-file.md"});
  CHECK(r.exit_code == 1);
  CHECK(r.err.empty());
  CHECK(r.out.find(" A\0new-file.md\0\0diff --git a/new-file.md b/new-file.md\n"s) !=
        std::string::npos);
  CHECK(r.out.ends_with("@@ -0,0 +1 @@\n+this is a new file\n\\ No newline at end of file\n"));
}

TEST(diff_initial) {
  check_diff(t, t.init());
}

TEST(diff_history) {
  auto repo = t.init();
  write_file(repo / "README.md", "hello world!");
  t.ok(repo, {"add", "."});
  Options opts;
  opts.input = "hello world!";
  t.ok(repo, {"commit", "-F", "-"}, opts);
  check_diff(t, repo);
}

TEST(output_range) {
  Options opts;
  opts.max_buffer = 1;
  auto e = t.failure([&] { t.run(t.root, {"-h"}, opts); });
  CHECK(e.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER");
  CHECK(e.cause == ErrorCause::range);
  CHECK(e.out == "u" && e.err.empty());
}

static fs::path committed_file(Fixture& t) {
  auto repo = t.init();
  write_file(repo / "file.txt", "some content");
  t.ok(repo, {"add", "."});
  t.ok(repo, {"commit", "-m", "added a file"});
  return repo;
}

TEST(show_index) {
  CHECK(t.ok(committed_file(t), {"show", ":file.txt"}).out == "some content");
}

TEST(show_missing_index) {
  check_error(t.run(t.init(), {"show", ":missing.txt"}), GitError::PathDoesNotExist);
}

TEST(show_missing_commit) {
  check_error(t.run(committed_file(t), {"show", "HEAD:missing.txt"}), GitError::PathDoesNotExist);
}

TEST(show_empty) {
  check_error(t.run(t.init(), {"show", "HEAD:missing.txt"}), GitError::InvalidObjectName);
}

TEST(show_outside) {
  check_error(t.run(committed_file(t), {"show", "--", "/missing.txt"}), GitError::OutsideRepository);
}

TEST(error_coverage) {
  std::set<GitError> expected, mapped;
  for (int i = 0; i < static_cast<int>(GitError::Count); ++i)
    expected.insert(static_cast<GitError>(i));
  for (const auto& pattern : detail::error_patterns()) mapped.insert(pattern.error);
  CHECK(expected.size() == 60);
  CHECK(mapped == expected);
}

TEST(missing_directory) {
  auto e = t.failure([&] { t.run(t.root / "missing", {"show", "HEAD"}); });
  CHECK(e.code == "ENOENT");
  CHECK(std::string(e.what()).find("Git failed to execute.") != std::string::npos);
}

TEST(parse_https_auth) {
  CHECK(parse_error(
      "fatal: Authentication failed for 'https://www.github.com/shiftkey/desktop.git/'") == GitError::HTTPSAuthenticationFailed);
}

TEST(parse_http_auth) {
  CHECK(parse_error(
      "fatal: Authentication failed for 'http://localhost:3000'") == GitError::HTTPSAuthenticationFailed);
}

TEST(parse_ssh_auth) {
  CHECK(parse_error(
      "fatal: Authentication failed") == GitError::SSHAuthenticationFailed);
}

TEST(parse_bad_revision) {
  CHECK(parse_error(
      "fatal: bad revision 'beta..origin/beta'") == GitError::BadRevision);
}

TEST(parse_unrelated_histories) {
  CHECK(parse_error(
      "fatal: refusing to merge unrelated histories") == GitError::CannotMergeUnrelatedHistories);
}

TEST(parse_gh001) {
  CHECK(parse_error(
      "remote: error: GH001: Large files detected. You may want to try Git Large File Storage - https://git-lfs.github.com.\n"
      "remote: error: Trace: 2bd2bfca1605d4e0847936332f1b6c07\n"
      "remote: error: See http://git.io/iEPt8g for more information.\n"
      "remote: error: File some-file.mp4 is 292.85 MB; this exceeds GitHub's file size limit of 100.00 MB\n"
      "To https://github.com/shiftkey/too-large-repository.git\n"
      " ! [remote rejected] master -> master (pre-receive hook declined)\n"
      "error: failed to push some refs to 'https://github.com/shiftkey/too-large-repository.git'") == GitError::PushWithFileSizeExceedingLimit);
}

TEST(parse_gh002) {
  CHECK(parse_error(
      "remote: error: GH002: Sorry, branch or tag names consisting of 40 hex characters are not allowed.\n"
      "remote: error: Invalid branch or tag name \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"\n"
      "To https://github.com/shiftkey/too-large-repository.git\n"
      " ! [remote rejected] aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa -> aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa (pre-receive hook declined)\n"
      "error: failed to push some refs to 'https://github.com/shiftkey/too-large-repository.git'") == GitError::HexBranchNameRejected);
}

TEST(parse_gh003) {
  CHECK(parse_error(
      "remote: error: GH003: Sorry, force-pushing to my-cool-branch is not allowed.\n"
      "To https://github.com/shiftkey/too-large-repository.git\n"
      " ! [remote rejected]  my-cool-branch ->  my-cool-branch (pre-receive hook declined)\n"
      "error: failed to push some refs to 'https://github.com/shiftkey/too-large-repository.git'") == GitError::ForcePushRejected);
}

TEST(parse_gh005) {
  CHECK(parse_error(
      "remote: error: GH005: Sorry, refs longer than 255 bytes are not allowed.\n"
      "To https://github.com/shiftkey/too-large-repository.git\n"
      "...") == GitError::InvalidRefLength);
}

TEST(parse_gh006_review) {
  CHECK(parse_error(
      "remote: error: GH006: Protected branch update failed for refs/heads/master.\n"
      "remote: error: At least one approved review is required\n"
      "To https://github.com/shiftkey-tester/protected-branches.git\n"
      " ! [remote rejected] master -> master (protected branch hook declined)\n"
      "error: failed to push some refs to 'https://github.com/shiftkey-tester/protected-branches.git'") == GitError::ProtectedBranchRequiresReview);
}

TEST(parse_gh006_force) {
  CHECK(parse_error(
      "remote: error: GH006: Protected branch update failed for refs/heads/master.\n"
      "remote: error: Cannot force-push to a protected branch\n"
      "To https://github.com/shiftkey/too-large-repository.git\n"
      " ! [remote rejected] master -> master (protected branch hook declined)\n"
      "error: failed to push some refs to 'https://github.com/shiftkey/too-large-repository.git'") == GitError::ProtectedBranchForcePush);
}

TEST(parse_gh006_delete) {
  CHECK(parse_error(
      "remote: error: GH006: Protected branch update failed for refs/heads/dupe.\n"
      "remote: error: Cannot delete a protected branch\n"
      "To https://github.com/tierninho-tester/trterdgdfgdf.git\n"
      "  ! [remote rejected] dupe (protected branch hook declined)\n"
      "error: failed to push some refs to 'https://github.com/tierninho-tester/trterdgdfgdf.git'") == GitError::ProtectedBranchDeleteRejected);
}

TEST(parse_gh006_status) {
  CHECK(parse_error(
      "remote: error: GH006: Protected branch update failed for refs/heads/master.\n"
      "remote: error: Required status check \"continuous-integration/travis-ci\" is expected.\n"
      "To https://github.com/Raul6469/EclipseMaven.git\n"
      "  ! [remote rejected] master -> master (protected branch hook declined)\n"
      "error: failed to push some refs to 'https://github.com/Raul6469/EclipseMaven.git") == GitError::ProtectedBranchRequiredStatus);
}

TEST(parse_gh007) {
  CHECK(parse_error(
      "remote: error: GH007: Your push would publish a private email address.\n"
      "remote: You can make your email public or disable this protection by visiting:\n"
      "remote: http://github.com/settings/emails") == GitError::PushWithPrivateEmail);
}

TEST(parse_lfs_attribute) {
  CHECK(parse_error(
      "The filter.lfs.clean attribute should be \"git-lfs clean -- %f\" but is \"git lfs clean %f\"") == GitError::LFSAttributeDoesNotMatch);
}

TEST(parse_lfs_warning) {
  CHECK(parse_error(
      "warning: the \"filter.lfs.clean\" attribute should be \"git-lfs clean -- %f\" but is \"incorrect-clean-command\"\n"
      "Run `git lfs install --force` to reset Git configuration.") == GitError::LFSAttributeDoesNotMatch);
}

TEST(parse_rename_failed) {
  CHECK(parse_error(
      "error: refname refs/heads/adding-renamefailed-error not found\n"
      "      fatal: Branch rename failed") == GitError::BranchRenameFailed);
}

TEST(parse_missing_index) {
  CHECK(parse_error(
      "fatal: path 'missing.txt' does not exist (neither on disk nor in the index).\n") == GitError::PathDoesNotExist);
}

TEST(parse_missing_commit) {
  CHECK(parse_error(
      "fatal: path 'missing.txt' does not exist in 'HEAD'\n") == GitError::PathDoesNotExist);
}

TEST(parse_invalid_object) {
  CHECK(parse_error(
      "fatal: invalid object name 'HEAD'.\n") == GitError::InvalidObjectName);
}

TEST(parse_outside_repo) {
  CHECK(parse_error(
      "fatal: /missing.txt: '/missing.txt' is outside repository\n") == GitError::OutsideRepository);
}

TEST(parse_lock_exists) {
  CHECK(parse_error(
      "Unable to create  'path_to_repo/.git/index.lock: File exists.\n"
      "\n"
      "Another git process seems to be running in this repository, e.g.\n"
      "an editor opened by 'git commit'. Please make sure all processes\n"
      "are terminated then try again. If it still fails, a git process\n"
      "may have crashed in this repository earlier:\n"
      "remove the file manually to continue.") == GitError::LockFileAlreadyExists);
}

TEST(parse_old_not_repo) {
  CHECK(parse_error(
      "fatal: Not a git repository (or any of the parent directories): .git") == GitError::NotAGitRepository);
}

TEST(parse_not_repo) {
  CHECK(parse_error(
      "fatal: not a git repository (or any of the parent directories): .git") == GitError::NotAGitRepository);
}

TEST(parse_no_merge) {
  CHECK(parse_error(
      "fatal: There is no merge to abort (MERGE_HEAD missing).\n") == GitError::NoMergeToAbort);
}

TEST(parse_no_remote) {
  CHECK(parse_error(
      "Your configuration specifies to merge with the ref 'refs/heads/tierninho-patch-1'\n"
      "from the remote, but no such ref was fetched.\n") == GitError::NoExistingRemoteBranch);
}

TEST(parse_overwritten) {
  CHECK(parse_error(
      "error: Your local changes to the following files would be overwritten by checkout:\n") == GitError::LocalChangesOverwritten);
  CHECK(parse_error(
      "error: The following untracked working tree files would be overwritten by checkout:\n") == GitError::LocalChangesOverwritten);
}

TEST(parse_unresolved) {
  CHECK(parse_error(
      "2-simple-rebase-conflict/LICENSE.md: needs merge\n"
      "You must edit all merge conflicts and then\n"
      "mark them as resolved using git add") == GitError::UnresolvedConflicts);
}

TEST(parse_gpg_sign) {
  CHECK(parse_error(
      "Rebasing (1/4)\n"
      "      Rebasing (2/4)\n"
      "      error: gpg failed to sign the data") == GitError::GPGFailedToSignData);
}

TEST(parse_host_down) {
  CHECK(parse_error(
      "\"Cloning into '/cloneablepath/'...\n"
      "fatal: unable to access 'https://github.com/Daniel-McCarthy/dugite.git/': Could not resolve host: github.com\n"
      "\"") == GitError::HostDown);
}

static void divergent(Fixture& t, bool rebase, bool committed, GitError expected) {
  auto repo = t.init();
  t.commit(repo, "# README", "initial commit");
  t.ok(repo, {"checkout", "-b", "my-branch"});
  t.commit(repo, "# README from my-branch", "modify README in my-branch");
  t.ok(repo, {"checkout", "-"});
  if (committed)
    t.commit(repo, "# README from default", "modify README in default");
  else
    write_file(repo / "README.md", "# README modified in master");
  check_error(t.run(repo, {rebase ? "rebase" : "merge", "my-branch"}), expected);
  auto conflicts = t.ok(repo, {"diff", "--name-only", "--diff-filter=U"}).out;
  CHECK(conflicts == (committed ? "README.md\n" : ""));
  if (!committed) CHECK(t.ok(repo, {"status", "--porcelain"}).out == " M README.md\n");
}

TEST(dirty_merge) {
  divergent(t, false, false, GitError::MergeWithLocalChanges);
}

TEST(dirty_rebase) {
  divergent(t, true, false, GitError::RebaseWithLocalChanges);
}

static void dirty_pull(Fixture& t, bool rebase, GitError expected) {
  auto bare = t.root / "remote";
  auto upstream = t.with_remote("upstream", bare);
  auto fork = t.with_remote("fork", bare);
  t.ok(fork, {"config", "pull.rebase", rebase ? "true" : "false"});
  t.commit(upstream, "# README", "added README");
  t.ok(upstream, {"push", "origin", "HEAD", "-u"});
  t.ok(fork, {"pull", "origin", "HEAD"});
  t.commit(upstream, "# README modified from upstream", "updated README");
  t.ok(upstream, {"push", "origin"});
  write_file(fork / "README.md", "# README modified from fork");
  check_error(t.run(fork, {"pull", "origin", "HEAD"}), expected);
  CHECK(t.ok(fork, {"show", "HEAD:README.md"}).out == "# README");
  CHECK(t.ok(fork, {"status", "--porcelain"}).out == " M README.md\n");
}

TEST(dirty_pull_merge) {
  dirty_pull(t, false, GitError::MergeWithLocalChanges);
}

TEST(dirty_pull_rebase) {
  dirty_pull(t, true, GitError::RebaseWithLocalChanges);
}

TEST(conflict_merge) {
  divergent(t, false, true, GitError::MergeConflicts);
}

TEST(conflict_rebase) {
  divergent(t, true, true, GitError::RebaseConflicts);
}

TEST(parse_modify_delete) {
  CHECK(parse_error(
      "CONFLICT (modify/delete): a/path/to/a/file.md deleted in HEAD and modified in 1234567 (A commit message). Version 1234567 (A commit message) of a/path/to/a/file.md left in tree.") == GitError::ConflictModifyDeletedInBranch);
}

TEST(parse_path_in_worktree) {
  CHECK(parse_error(
      "fatal: path 'README.md' exists on disk, but not in '4b825dc642cb6eb9a060e54bf8d69288fbee4904'") == GitError::PathExistsButNotInRef);
}

TEST(parse_secret_push) {
  CHECK(parse_error(
      "Enumerating objects: 8, done.\n"
      "Counting objects:  12% (1/8)\n"
      "Counting objects:  25% (2/8)\n"
      "Counting objects:  37% (3/8)\n"
      "Counting objects:  50% (4/8)\n"
      "Counting objects:  62% (5/8)\n"
      "Counting objects:  75% (6/8)\n"
      "Counting objects:  87% (7/8)\n"
      "Counting objects: 100% (8/8)\n"
      "Counting objects: 100% (8/8), done.\n"
      "Delta compression using up to 10 threads\n"
      "Compressing objects:  25% (1/4)\n"
      "Compressing objects:  50% (2/4)\n"
      "Compressing objects:  75% (3/4)\n"
      "Compressing objects: 100% (4/4)\n"
      "Compressing objects: 100% (4/4), done.\n"
      "Writing objects:  16% (1/6)\n"
      "Writing objects:  33% (2/6)\n"
      "Writing objects:  50% (3/6)\n"
      "Writing objects:  66% (4/6)\n"
      "Writing objects:  83% (5/6)\n"
      "Writing objects: 100% (6/6)\n"
      "Writing objects: 100% (6/6), 618 bytes | 618.00 KiB/s, done.\n"
      "Total 6 (delta 1), reused 0 (delta 0), pack-reused 0 (from 0)\n"
      "remote: Resolving deltas:   0% (0/1)        \n"
      "remote: Resolving deltas: 100% (1/1)        \n"
      "remote: Resolving deltas: 100% (1/1), done.        \n"
      "remote: error: GH013: Repository rule violations found for refs/heads/main.        \n"
      "remote: \n"
      "remote: - GITHUB PUSH PROTECTION        \n"
      "remote:   —————————————————————————————————————————        \n"
      "remote:     Resolve the following violations before pushing again        \n"
      "remote: \n"
      "remote:     - Push cannot contain secrets        \n"
      "remote: \n"
      "remote:             \n"
      "remote:      (?) Learn how to resolve a blocked push        \n"
      "remote:      https://docs.github.com/code-security/secret-scanning/working-with-secret-scanning-and-push-protection/working-with-push-protection-from-the-command-line#resolving-a-blocked-push        \n"
      "remote:             \n"
      "remote:             \n"
      "remote:       —— GitHub Personal Access Token ——————————————————————        \n"
      "remote:        locations:        \n"
      "remote:          - commit: a6cf64dbe7fcefb6d90238a8d13d831db5dec3e9        \n"
      "remote:            path: README.md:4        \n"
      "remote:          - commit: 34800b208dd1432b6d7bff2789e09a3c89ab037d        \n"
      "remote:            path: README.md:4        \n"
      "remote:          - commit: a6cf64dbe7fcefb6d90238a8d13d831db5dec3e9        \n"
      "remote:            path: README.md:5        \n"
      "remote:          - commit: a6cf64dbe7fcefb6d90238a8d13d831db5dec3e9        \n"
      "remote:            path: README.md:6        \n"
      "remote:             \n"
      "remote:        (?) To push, remove secret from commit(s) or follow this URL to allow the secret.        \n"
      "remote:        https://github.com/tidy-dev/public_playground/security/secret-scanning/unblock-secret/2w2db5WJQCitzO0A2UDh0yyB3Ob        \n"
      "remote:             \n"
      "remote: \n"
      "remote: \n"
      "To https://github.com/tidy-dev/public_playground.git\n"
      " ! [remote rejected] main -> main (push declined due to repository rule violations)\n"
      "error: failed to push some refs to 'https://github.com/tidy-dev/public_playground.git'\n") == GitError::PushWithSecretDetected);
}
}  // namespace tests
