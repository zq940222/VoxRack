CREATE TABLE IF NOT EXISTS feedback (
  id TEXT PRIMARY KEY,
  created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
  status TEXT NOT NULL DEFAULT 'new' CHECK (status IN ('new', 'planned', 'in_progress', 'resolved', 'closed')),
  category TEXT NOT NULL CHECK (category IN ('bug', 'feature', 'other')),
  source TEXT NOT NULL CHECK (source IN ('desktop', 'website')),
  title TEXT NOT NULL,
  details TEXT NOT NULL,
  environment TEXT NOT NULL,
  contact TEXT NOT NULL
);
CREATE INDEX IF NOT EXISTS feedback_queue ON feedback(status, created_at DESC);

-- Keep temporary abuse controls separate from permanent submissions.
CREATE TABLE IF NOT EXISTS feedback_limits (
  bucket TEXT PRIMARY KEY,
  expires INTEGER NOT NULL,
  attempts INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS feedback_limits_expiry ON feedback_limits(expires);

-- Separate tables keep upgrades idempotent for databases with existing reports.
CREATE TABLE IF NOT EXISTS feedback_review (
  id TEXT PRIMARY KEY REFERENCES feedback(id) ON DELETE CASCADE,
  signature TEXT,
  note TEXT NOT NULL DEFAULT '',
  spam INTEGER NOT NULL DEFAULT 0 CHECK (spam IN (0, 1)),
  revision INTEGER NOT NULL DEFAULT 0,
  updated_at TEXT
);
CREATE INDEX IF NOT EXISTS feedback_spam ON feedback_review(signature) WHERE spam = 1;
CREATE INDEX IF NOT EXISTS feedback_chronology ON feedback(created_at DESC, id DESC);

CREATE TABLE IF NOT EXISTS feedback_sessions (
  token_hash TEXT PRIMARY KEY,
  expires INTEGER NOT NULL
);
