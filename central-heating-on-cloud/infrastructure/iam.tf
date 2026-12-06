data "aws_iam_policy_document" "lambda_assume_role" {
  statement {
    actions = ["sts:AssumeRole"]

    principals {
      type        = "Service"
      identifiers = ["lambda.amazonaws.com"]
    }
  }
}

resource "aws_iam_role" "command_centre" {
  name               = "${var.service_name}-command-centre"
  assume_role_policy = data.aws_iam_policy_document.lambda_assume_role.json
}

resource "aws_iam_role_policy_attachment" "command_centre_basic_execution" {
  role       = aws_iam_role.command_centre.name
  policy_arn = "arn:aws:iam::aws:policy/service-role/AWSLambdaBasicExecutionRole"
}

# Union of what every route needs — status-ingest, mint-desired-state-url,
# latest-status, and set-desired-state all run in the same function/role now
# that there's no differing memory/timeout need to justify splitting them.
# See AWS-BACKEND-SPEC.md §5.
data "aws_iam_policy_document" "command_centre_inline" {
  statement {
    sid       = "WriteStatusHistory"
    actions   = ["dynamodb:PutItem"]
    resources = [aws_dynamodb_table.status.arn]
  }

  # For the app's latest-status route.
  statement {
    sid       = "ReadLatestStatus"
    actions   = ["dynamodb:Query"]
    resources = [aws_dynamodb_table.status.arn]
  }

  # Without this, a missing current.txt makes GetObject return 403
  # (AccessDenied) instead of 404 (NoSuchKey) - S3 can't distinguish "this
  # key doesn't exist" from "you're not allowed to know" without
  # s3:ListBucket on the bucket itself, and defaults to the more
  # conservative 403. Invisible as long as current.txt exists;
  # UpdateDesiredStateAsync's 404-means-fresh-start handling in Routes.cs
  # silently breaks without it the moment the object is ever deleted -
  # confirmed live on 2026-12-06 when deleting current.txt to get a fresh
  # start turned every write into a 500 until the object existed again.
  statement {
    sid       = "ListDesiredStateBucket"
    actions   = ["s3:ListBucket"]
    resources = [aws_s3_bucket.desired_state.arn]
  }

  # GetObject here isn't for the mint call itself (presigning is a local,
  # offline signature computation) — it's what lets the *presigned URL*
  # actually work when the hub later uses it, since S3 checks the signing
  # identity's permissions at request time, not at presign time.
  statement {
    sid       = "PresignDesiredStateRead"
    actions   = ["s3:GetObject"]
    resources = ["${aws_s3_bucket.desired_state.arn}/current.txt"]
  }

  # For the app's set-desired-state route.
  statement {
    sid       = "WriteDesiredState"
    actions   = ["s3:PutObject"]
    resources = ["${aws_s3_bucket.desired_state.arn}/current.txt"]
  }
}

resource "aws_iam_role_policy" "command_centre_inline" {
  name   = "${var.service_name}-command-centre"
  role   = aws_iam_role.command_centre.id
  policy = data.aws_iam_policy_document.command_centre_inline.json
}
