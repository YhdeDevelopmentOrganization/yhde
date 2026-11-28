-- 031: credit in GitHub snapshots (github_snapshots.md §4). A snapshot is one
-- commit by whoever takes it; teammates who changed the project since the
-- last one can be named in it as GitHub co-authors. Only people who signed in
-- with GitHub (their username is kept for GitHub's no-reply address) and who
-- allowed it for that project, here, are ever named.

ALTER TABLE oauth_links ADD COLUMN IF NOT EXISTS login TEXT NOT NULL DEFAULT '';

CREATE TABLE IF NOT EXISTS git_credit (
    project_id  UUID        NOT NULL REFERENCES projects(project_id),
    user_id     UUID        NOT NULL REFERENCES users(user_id),
    allowed_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (project_id, user_id)
);
