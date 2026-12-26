using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace BrainTumbler
{
    // The Cut Content tab: convert leftover levels from the player's own disc image, and play them
    partial class LauncherForm
    {
        const int CutContentPageIndex = 7;
        const string DiscHelp = "An .iso file of your own US copy. It's only read, never changed";

        readonly List<Control> cutLevelCards = new List<Control>();
        List<CutLevel> cutLevels = new List<CutLevel>();
        InkLabel lblDisc, lblCutLevel;
        FluentCombo cbCutLevel;
        FluentButton btnDisc, btnPlayCut, btnRemoveCut;
        bool cutContentBusy, changingCutLevels;
        string cutLevelGameDir;

        Surface BuildCutContentPage()
        {
            var page = NewPage();
            int y = AddHeading(page, "Levels From the PS2 Disc", 4);
            y = AddNote(page, y, "11 unfinished levels that only the PS2 disc has. Nothing is saved while you play one.");
            y = AddCutRow(page, y, "PS2 Disc Image", DiscHelp, btnDisc = HostingButton("Choose...", false, ChooseDisc), out lblDisc);
            int first = page.Controls.Count;
            InkLabel unused;
            cbCutLevel = new FluentCombo { Width = 250 };
            cbCutLevel.SelectedIndexChanged += (o, e) => ShowCutLevel();
            y = AddCutRow(page, y, "Level", "", cbCutLevel, out lblCutLevel);
            y = AddCutRow(page, y, "Play Level", "Starts single player in this level, with your gameplay options",
                btnPlayCut = HostingButton("Play Level", true, PlayCutLevel), out unused);
            AddCutRow(page, y, "Remove Levels", "Takes the converted levels out of the game folder",
                btnRemoveCut = HostingButton("Remove", false, RemoveCutLevels), out unused);
            cutLevelCards.AddRange(page.Controls.Cast<Control>().Skip(first));
            ShowCutLevels(cutLevels);
            return page;
        }

        int AddCutRow(Surface page, int y, string title, string help, Control control, out InkLabel sub)
        {
            var card = AddCard(page, y, 58);
            var name = Theme.Label(title, Theme.BodyStrong);
            name.Location = new Point(16, 10);
            card.Controls.Add(name);
            sub = Theme.Label(help, Theme.Caption, Ink.Secondary);
            sub.Location = new Point(16, 32);
            card.Controls.Add(sub);
            control.Location = new Point(card.Width - control.Width - 16, 13);
            control.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            control.AccessibleName = control is FluentButton ? control.Text : title;
            card.Controls.Add(control);
            return y + 64;
        }

        void ShowCutLevels(List<CutLevel> levels)
        {
            if (!levels.Select(l => l.Name).SequenceEqual(cutLevels.Select(l => l.Name)))
            {
                cutLevels = levels;
                cbCutLevel.Items.Clear();
                foreach (var level in levels) cbCutLevel.Items.Add(level.Title);
                if (levels.Count > 0) cbCutLevel.SelectedIndex = 0;
            }
            foreach (var card in cutLevelCards) card.Visible = cutLevels.Count > 0;
            ShowCutLevel();
        }

        void ShowCutLevel()
        {
            int i = cbCutLevel.SelectedIndex;
            lblCutLevel.Text = i >= 0 && i < cutLevels.Count ? cutLevels[i].About.TrimEnd('.') : "";
        }

        // Shows the levels that are in the game folder now
        void ReloadCutLevels()
        {
            if (!cutContentBusy) WorkOnCutLevels(gameDir => { }, null);
        }

        void ChooseDisc()
        {
            using (var dialog = new OpenFileDialog { Title = "Choose Your PS2 Disc Image", Filter = "Disc image (*.iso)|*.iso" })
            {
                if (dialog.ShowDialog(this) != DialogResult.OK) return;
                var image = dialog.FileName;
                lblDisc.Text = "Reading the disc image...";
                WorkOnCutLevels(gameDir => CutContent.Add(image, gameDir, text => OnUi(() => lblDisc.Text = text)), "The levels are ready to play.");
            }
        }

        void RemoveCutLevels()
        {
            WorkOnCutLevels(CutContent.Remove, "The levels are out of the game folder.");
        }

        // Runs a task beside the window, then shows the levels that are there. Without a `done` text it's silent.
        void WorkOnCutLevels(Action<string> task, string done)
        {
            var gameDir = tbGameDir.Text.Trim();
            if (cutContentBusy) return;
            if (done != null && (gameWatch.Enabled || GameRunning()))
            {
                lblDisc.Text = DiscHelp;
                MessageDialog.Show(this, "Cut Content", "Close Psychonauts first.", Severity.Info);
                return;
            }
            changingCutLevels = done != null;
            SetCutContentBusy(true);
            Task.Factory.StartNew(() =>
            {
                string error = null;
                var levels = new List<CutLevel>();
                try { task(gameDir); }
                catch (Exception ex) { error = ex.Message; }
                try { levels = CutContent.Levels(gameDir); }
                catch (Exception ex) { error = error ?? ex.Message; }
                OnUi(() =>
                {
                    changingCutLevels = false;
                    SetCutContentBusy(false);
                    lblDisc.Text = DiscHelp;
                    ShowCutLevels(levels);
                    if (done == null) return;
                    if (error != null) MessageDialog.Show(this, "Cut Content", error, Severity.Error);
                    else statusLabel.Text = done;
                });
            });
        }

        void SetCutContentBusy(bool busy)
        {
            cutContentBusy = busy;
            btnDisc.Enabled = btnPlayCut.Enabled = btnRemoveCut.Enabled = !busy;
        }

        void PlayCutLevel()
        {
            int i = cbCutLevel.SelectedIndex;
            if (i < 0 || i >= cutLevels.Count) return;
            if (gameWatch.Enabled || GameRunning())
            {
                MessageDialog.Show(this, "Cut Content", "Close Psychonauts first.", Severity.Info);
                return;
            }
            StartGame(false, () =>
            {
                cutLevelGameDir = tbGameDir.Text.Trim();
                if (LaunchGame(cutLevels[i].Name)) return true;
                ForgetCutLevel();
                return false;
            });
        }

        // The game reads its settings file when it starts. The level is taken out again after that, so that
        // starting the game from Steam later opens the story.
        void ForgetCutLevel(bool reportFailure = true)
        {
            if (string.IsNullOrEmpty(cutLevelGameDir)) return;
            // Settings may now point to a different installation.
            try
            {
                LauncherCore.ForgetCutLevel(cutLevelGameDir);
                cutLevelGameDir = null;
            }
            catch (Exception ex)
            {
                // The watcher retries on each tick. Report a persistent error when it stops.
                if (reportFailure)
                    MessageDialog.Show(this, "Cut Content",
                        "Could not clear the selected level. Start Single Player from Brain Tumbler before opening the game from Steam or GOG.\n\n" + ex.Message,
                        Severity.Error);
            }
        }
    }
}
