import { COMPANY } from "../company"
import { OFFICIAL, SITE, operatorName } from "@/world/site"
import { href } from "../chrome"
import { PageTop, Prose, WithToc } from "../parts"

// A real screenshot of the YHDE panel or the editor (client/tests/shots
// takes them). Opens full size when clicked.
function Shot({ src, alt, caption, narrow }: { src: string; alt: string; caption?: string; narrow?: boolean }) {
  const url = `/ui/media/guide/${src}.png`
  return (
    <figure className="mt-6">
      <a href={url} target="_blank" rel="noreferrer" className={narrow ? "inline-block overflow-hidden rounded-xl ring-1 ring-white/10" : "block overflow-hidden rounded-xl ring-1 ring-white/10"}>
        {/* The panel pictures are shown at their real size: scaled up, the editor's text blurs. */}
        <img src={url} alt={alt} loading="lazy" className={narrow ? "block h-auto max-w-full" : "block h-auto w-full"} />
      </a>
      {caption ? <figcaption className="mt-2 text-sm text-dim">{caption}</figcaption> : null}
    </figure>
  )
}

// The oldest Godot the add-on runs on (compatibility_minimum in
// yhde.gdextension; the server's AddonStore.OldestGodot for other pages).
const GODOT = "4.7"

const TOC = [
  { id: "requirements", label: "What you need" },
  { id: "invited", label: "I was invited" },
  { id: "start", label: "Start a project" },
  { id: "share-a-game", label: "Share a game you have" },
  { id: "working", label: "Working together" },
  { id: "offline", label: "Offline and reconnecting" },
  { id: "updates", label: "Updating YHDE" },
  { id: "git", label: "YHDE and Git" },
  { id: "github", label: "Snapshots to GitHub" },
  { id: "troubleshooting", label: "Troubleshooting" },
  ...(OFFICIAL ? [{ id: "own-server", label: "Run your own server" }] : []),
]

export function Docs() {
  return (
    <>
      <PageTop title="Getting" accent="started" lead="Get your team into the same Godot project. It takes a few minutes." />
      <WithToc toc={TOC}>
        <Prose>
          {OFFICIAL ? (
            <figure className="mb-12">
              <video
                className="aspect-video w-full rounded-2xl bg-card"
                src="/ui/media/yhde-tutorial.mp4"
                poster="/ui/media/yhde-tutorial.jpg"
                controls
                playsInline
                preload="metadata"
                aria-label="Setting up YHDE: making an account and a project, inviting a teammate, installing the add-on in Godot and signing in."
              />
              <figcaption className="mt-3 text-sm text-dim">Recorded with YHDE 0.6.8, before joining got shorter. The steps below are the current way.</figcaption>
            </figure>
          ) : null}
          <h2 id="requirements">What you need</h2>
          <ul>
            <li>
              <strong>Godot {GODOT} or newer</strong>, on Windows, macOS or Linux, from <a href="https://godotengine.org/download/" rel="noreferrer">godotengine.org</a>.
            </li>
            <li>An internet connection. YHDE keeps working when it drops for a while.</li>
            <li>A free {OFFICIAL ? "YHDE account" : "account on this server"}. You make it while joining.</li>
          </ul>

          <h2 id="invited">I was invited</h2>
          <ol>
            <li>
              Open the invite link and press <strong>Download</strong>.
            </li>
            <li>
              In Godot, press <strong>Import</strong>, pick the zip, then press <strong>Import</strong> again.
            </li>
            <li>
              In the YHDE panel on the right, press <strong>Join</strong>. Sign in or make an account if your browser asks. The game's files arrive.
            </li>
          </ol>
          <Shot src="panel-invite" narrow alt="The YHDE panel saying Alex invited you to Skyhop, with a Join Skyhop button." caption="What the YHDE panel shows when you open a game from an invite link." />
          <p>
            Your browser opens a YHDE page with a code. Check that it is the same code the panel shows, then approve it. Godot finds out by itself; you don't
            need to copy anything back.
          </p>
          <Shot src="web-signin" alt="The YHDE sign-in page in the browser, saying Godot is waiting." caption="The page Godot opens. Sign in, or press Make an account." />
          <Shot src="web-approve" alt="The YHDE page asking Sign in to YHDE in Godot?, with the code and an Allow button." caption="Check the code against the one in Godot, then press Allow." />
          <Shot src="panel-browser" narrow alt="The YHDE panel asking you to finish signing in in your browser, showing the code KQRT-7WPM." caption="While you sign in in the browser. If the page closed, press Open the browser again." />
          <Shot src="panel-done" narrow alt="The YHDE panel saying You're in." caption="When the files are in, the panel says so. From here on you edit together." />
          <p>
            Got a code instead of a link? Sign in on <a href={href("/app#/projects")}>the YHDE website</a> and type it under{" "}
            <strong>I was invited</strong>.
          </p>

          <h2 id="start">Start a project</h2>
          <ol>
            <li>
              <a href={href("/app#/projects")}>Sign in</a> (or make an account), press <strong>Start a project</strong> and name it.
              {OFFICIAL ? " During the beta this needs an access code from us." : null}
            </li>
            <li>
              Press <strong>Download</strong>, open the zip in Godot with <strong>Import</strong>, and press <strong>Join</strong> in the YHDE panel.
            </li>
            <li>
              Press <strong>Invite people</strong> and send the link. Pick <strong>Can edit</strong> for a teammate, or <strong>Can only watch</strong>{" "}
              for a playtester. Each link is for one person.
            </li>
          </ol>

          <h2 id="share-a-game">Share a game you have</h2>
          <ol>
            <li>
              <a href="/addon/yhde-addon.zip">Download YHDE</a>. Open your game in Godot, go to the <strong>Asset Store</strong> tab at the top, press{" "}
              <strong>Import…</strong>, pick the file and press <strong>Install</strong>. Then turn YHDE on under Project, Project Settings, Plugins.
            </li>
            <li>
              In the YHDE panel on the right, press <strong>Sign in</strong>, then <strong>Share this game</strong>. Your files go up once.
              Files your <code>.gitignore</code> leaves out (exports, the <code>android</code> folder) stay on your computer.
            </li>
            <li>
              Press <strong>Invite people</strong> and send the link.
            </li>
          </ol>
          <Shot src="editor-signin" alt="The Godot editor with a 3D level open and the YHDE panel on the right showing Sign in to YHDE." caption="The YHDE panel is a tab in the dock on the right, where the Inspector is. Until you sign in it shows one button." />
          <Shot src="panel-pick" narrow alt="The YHDE panel listing your projects, Skyhop and Night Market, and a Share this game button." caption="Signed in: pick a project to open it in this folder, or share the game you have open." />
          <p>Your name in Godot is your account's name, so your teammates always know who is who.</p>

          <h2 id="working">Working together</h2>
          <ul>
            <li>Everyone's cursor, selection and name show up in the 2D and 3D views. Click a name in the YHDE panel to follow what they see.</li>
            <li>Every change to nodes and Inspector properties reaches your team in milliseconds. You don't need to save to share.</li>
            <li>Ctrl+Z undoes your own last change, never a teammate's.</li>
            <li>If two people change the same property at the same moment, the most recent change wins for everyone. Nothing ends up broken.</li>
            <li>Use the chat and comments in the YHDE panel to talk about what you're doing.</li>
          </ul>
          <Shot src="editor-live" alt="The Godot editor connected to YHDE, with the YHDE panel listing who is in the project." caption="Connected: the panel lists who is here, and the tabs hold chat, comments and what everyone changed." />
          <Shot src="panel-people" narrow alt="The People tab of the YHDE panel with Maya in the project." />

          <h2 id="offline">Offline and reconnecting</h2>
          <p>
            If your connection drops, keep working. The YHDE panel shows how many changes are waiting, keeps them even if Godot closes, and sends them in
            order when you're back online.
          </p>

          <h2 id="updates">Updating YHDE</h2>
          <p>
            When a new version is out, the YHDE panel shows <strong>Update</strong>. It downloads the update, checks it, installs it, and offers to
            restart Godot. See <a href={href("/changelog")}>what's new</a>.
          </p>

          <h2 id="git">YHDE and Git</h2>
          <p>
            Keep using Git for history and releases. YHDE is for working together live. The <code>addons/yhde</code> folder belongs to each person's own
            setup, so you can leave it out of your repository.
          </p>
          <p>
            YHDE reads your <code>.gitignore</code>: what Git leaves out, YHDE leaves out too, such as exports and the <code>android</code> build folder.
            To leave out something only from YHDE, or to share something Git leaves out, put a <code>.yhdeignore</code> next to your{" "}
            <code>.gitignore</code>. It uses the same rules, and a line starting with <code>!</code> brings a file back.
          </p>

          <h2 id="github">Snapshots to GitHub</h2>
          <p>
            A snapshot saves the whole project as it is right now to a GitHub repository, as one commit. It is your backup and your history outside
            YHDE. Set it up once:
          </p>
          <ol>
            <li>
              Install Git from <a href="https://git-scm.com/downloads" rel="noreferrer">git-scm.com</a> if you don't have it.
            </li>
            <li>
              On GitHub, press <strong>New repository</strong>, give it a name, keep it private if you like, and leave it empty (no README). Copy its
              address, for example <code>https://github.com/you/your-game.git</code>.
            </li>
            <li>
              Sign Git in to GitHub on this computer. On Windows, Git does this the first time it pushes: a browser window asks you to sign in. On macOS
              and Linux, install the <a href="https://cli.github.com" rel="noreferrer">GitHub CLI</a> and run <code>gh auth login</code>, then{" "}
              <code>gh auth setup-git</code>.
            </li>
            <li>
              Tell Git your name once, in a terminal: <code>git config --global user.name "Your Name"</code> and{" "}
              <code>git config --global user.email you@example.com</code>.
            </li>
            <li>
              In the YHDE panel, open the <strong>Team</strong> tab. Under <strong>GitHub snapshots</strong>, paste the repository's address. Leave the
              branch empty to use <code>main</code>.
            </li>
            <li>
              Write what the snapshot is in <strong>Commit message</strong>, for example "Boss fight first pass", and press{" "}
              <strong>Snapshot now</strong>.
            </li>
            <li>
              YHDE lists who changed the project since the last snapshot. Tick the teammates you want to credit, then press{" "}
              <strong>Commit and push</strong>. The panel says <strong>Snapshot pushed</strong> when it is on GitHub.
            </li>
          </ol>
          <Shot src="panel-snapshot" narrow alt="The GitHub snapshots section with a commit message, Maya ticked to be credited, Lee and Kim listed with why they can't be, and a Commit and push button." caption="Before the push: your message, and who to credit." />
          <h3>Being credited</h3>
          <p>
            Credited teammates show up on the commit on GitHub, with their avatar, as co-authors. You are the author of the snapshots you take. A
            teammate can only be credited when both are true:
          </p>
          <ul>
            <li>
              They signed in to YHDE with GitHub once (on the website, under Account, Sign-in methods), so their GitHub account is known.
            </li>
            <li>
              They ticked <strong>Credit me in this project's snapshots</strong> in the Team tab of this project. It is off until they turn it on.
            </li>
          </ul>
          <p>
            The commit names them through GitHub's private no-reply address, so no real email address goes into the history. Teammates who changed
            something but can't be credited are listed with the reason, so you know why.
          </p>
          <h3>Snapshots on a timer</h3>
          <p>
            Pick <strong>Every 30 minutes</strong> or <strong>Every 2 hours</strong> and snapshots happen by themselves while Godot is open, with the
            message "Snapshot" and the date. They credit everyone who allowed it and changed something, and they skip a turn when nothing changed.
          </p>
          <ul>
            <li>Your <code>.gitignore</code> decides what goes in. A project without one gets Godot's usual one.</li>
            <li>Several teammates can take snapshots of the same project. They never conflict: each one is made on top of the newest.</li>
            <li>
              Already using Git in that folder yourself? Snapshots don't touch what you have staged and don't switch your branch.
            </li>
          </ul>

          <h2 id="troubleshooting">Troubleshooting</h2>
          <h3>“YHDE needs Godot {GODOT} or newer”</h3>
          <p>
            Install a newer Godot from <a href="https://godotengine.org/download/" rel="noreferrer">godotengine.org</a> and open the project again. Nothing
            in your project was changed.
          </p>
          <h3>“YHDE can't start on this computer”</h3>
          <p>A file of YHDE is missing. Press <strong>Get YHDE again</strong> in the panel, put it in your project the same way, and restart Godot.</p>
          <h3>Connect doesn't work</h3>
          <ul>
            <li>Check that you're online and that your network allows secure web connections (port 443).</li>
            <li>
              If your invite link doesn't work, it may have run out, been used or been turned off. Ask the person who sent it for a new one.
            </li>
            <li>
              Check the <a href={href("/status")}>status page</a> to see whether the servers are up.
            </li>
          </ul>
          <h3>A plugin works for me but not for my teammate</h3>
          <p>
            Update YHDE to 0.7.5 on both computers. Older versions didn't send folders that start with a dot, and some plugins (OpenXR Vendors, for
            example) keep their libraries in one. If the plugin has code, your teammate accepts it once in the YHDE panel before it is written.
          </p>
          <h3>“Restart the editor” after a teammate changed a setting</h3>
          <p>
            Some project settings (XR, the renderer, the physics engine, autoloads) only take effect when Godot starts. Save, then choose Project, Reload
            Current Project.
          </p>
          <h3>“… was imported again and again” or “changes again every time”</h3>
          <p>
            Something keeps rewriting that file, often an import setting or a tool script. YHDE stops after a few tries so nothing loops. Check the file's
            import settings, or for a <code>.blend</code>, that Blender is set up under Editor Settings, FileSystem, Import.
          </p>
          <h3>A snapshot says GitHub refused the sign-in</h3>
          <p>
            Git on this computer isn't signed in to GitHub yet. Do step 3 of <a href="#github">Snapshots to GitHub</a> and press{" "}
            <strong>Snapshot now</strong> again.
          </p>
          <h3>I don't see a teammate's changes</h3>
          <p>Check that you both show Live in the YHDE panel and are in the same project. Changes to a scene show up once it is open.</p>
          <h3>Still stuck?</h3>
          {OFFICIAL ? (
            <p>
              Email <a href={`mailto:${COMPANY.support}`}>{COMPANY.support}</a> with your Godot version, your operating system and what the YHDE panel
              says.
            </p>
          ) : (
            <p>
              Ask {operatorName()}
              {SITE.operator?.email ? (
                <>
                  {" "}at <a href={`mailto:${SITE.operator.email}`}>{SITE.operator.email}</a>
                </>
              ) : null}{" "}
              with your Godot version, your operating system and what the YHDE panel says. They run this server.
            </p>
          )}
          {OFFICIAL ? (
            <>
              <h2 id="own-server">Run your own server</h2>
              <p>
                YHDE is open source. The server and the add-on's native core are under the AGPL-3.0, and the add-on's scripts under MIT. To run a
                server for your own team, follow the{" "}
                <a href="https://github.com/YhdeDevelopmentOrganization/yhde/blob/main/docs/setup_your_server.md" rel="noreferrer">
                  step-by-step setup guide
                </a>{" "}
                on GitHub. It takes about 30 minutes on one small server, and no server experience is needed.
              </p>
            </>
          ) : null}
        </Prose>
      </WithToc>
    </>
  )
}
