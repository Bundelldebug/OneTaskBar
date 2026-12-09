# Reference widgets

In companion mode, Settings > top bar widgets lists the optional provider and local cards. The shortcut row stays on the bottom taskbar.

## External source cards

These cards render snapshots you explicitly install. One TaskBar does not sign in, read credentials or send them on your behalf. Until a snapshot is provided the card shows an empty state. Open data folder opens the app's Data\widget-data folder. Synthetic test screenshots say Sample data and are never loaded by default.

| File | Widget variants |
| --- | --- |
| github.json, linear.json | Repositories, reviews and issue lists |
| watchlist.json, coins.json | Imported quotes, marked not live |
| stripe.json, polar.json, dodo.json, paddle.json | Full and chart variants |
| shopify.json, gumroad.json, lemon.json | Sales/revenue |
| revenue.json | Total revenue and goal |
| youtube.json, supabase.json, plausible.json | Channel, request and site metrics |

Each file is UTF-8 JSON (version 1, max 192 KiB). Example, with synthetic values:

    {"version":1,"value":"$120","compact":"$120 · 8 orders","subtitle":"Today's sales","as_of":"2026-12-09 12:00","series":[10,30,18,41,21],"chart_label":"Daily sales","stats":[{"label":"This week","value":"$412"}],"rows":[{"label":"Refunds","value":"-$12","detail":"Last 30 days"}]}

- Optional periods.today, periods.week or periods.month have their own value and may include subtitle, series, rows, and chart_label. Sections group rows by title. A row may include a status (-1 issue, 1 healthy) or fraction (0 to 1) for ranked bars.
- test, sandbox and eur are optional complete version-1 alternatives. Switches appear only if those datasets exist. Amounts are read as entered; the app never converts or silently combines currencies. For revenue progress give fraction (0 to 1) and goal.
- Label delays in as_of or subtitle. Never include passwords, access tokens, personal email contents or payment details.
- The dashboard button opens a provider only when clicked. There is no automatic sign-in, provider download, or market data feed in the snapshot reader.

## Scope

The visual checklist includes Calendar, To-dos, GitHub, weather, Claude and Codex, Stripe/Polar/Dodo/Paddle (both versions), Shopify, Linear, watchlist, Pomodoro, Lemon Squeezy, top processor apps, YouTube, screen time, day timeline, total revenue, world time, Supabase, coin prices, AI limits and Plausible. The motion checklist covers Demo, Look, Home, Day, Music, Switch, Search, Code, Timer, File, Words and Buds. A local capture is not evidence that an external account was connected.
