#nullable disable

namespace Lmb.Demo.MediaPlayer
{
    partial class PlayerForm
    {
        /// <summary>Required designer variable.</summary>
        private System.ComponentModel.IContainer components = null;

        /// <summary>Clean up any resources being used.</summary>
        /// <param name="disposing">true if managed resources should be disposed; otherwise, false.</param>
        protected override void Dispose(bool disposing)
        {
            if (disposing && (components != null))
            {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        #region Windows Form Designer generated code

        /// <summary>
        /// Required method for Designer support - do not modify
        /// the contents of this method with the code editor.
        /// </summary>
        private void InitializeComponent()
        {
            this.menuStrip = new System.Windows.Forms.MenuStrip();
            this.mediaMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.openMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.addToPlaylistMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.addLayerMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.saveFrameMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.mediaSeparator = new System.Windows.Forms.ToolStripSeparator();
            this.quitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.playbackMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.playPauseMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.stopMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.nextFrameMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.prevFrameMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.playbackSeparator1 = new System.Windows.Forms.ToolStripSeparator();
            this.nextInPlaylistMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.prevInPlaylistMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.playbackSeparator2 = new System.Windows.Forms.ToolStripSeparator();
            this.speedMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.speed0_25MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed0_5MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed0_75MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed1MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed1_25MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed1_5MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed2MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed3MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.speed5MenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.repeatMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.autoPlayMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.rangesMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.markStartMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.markEndMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.selectNextRangeMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.selectPrevRangeMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.deleteRangeMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.clearRangesMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.rangesSeparator = new System.Windows.Forms.ToolStripSeparator();
            this.playSelectedOnlyMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.rangesEnabledMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.audioMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.muteMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.volumeUpMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.volumeDownMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.videoMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.stillMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.effectsMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.rotateMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.videoSeparator = new System.Windows.Forms.ToolStripSeparator();
            this.hardwareOffMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.hardwareAutoMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.viewMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.fullscreenMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.fitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.originalMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.viewSeparator = new System.Windows.Forms.ToolStripSeparator();
            this.builtinPanelMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.ownPanelMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.hoverPreviewMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.minimapMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.statusStrip = new System.Windows.Forms.StatusStrip();
            this.statusLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.split = new System.Windows.Forms.SplitContainer();
            this.View = new Lmb.WinForms.LoupeMediaBoxControl();
            this.playlist = new System.Windows.Forms.ListBox();
            this.playlistButtons = new System.Windows.Forms.FlowLayoutPanel();
            this.addButton = new System.Windows.Forms.Button();
            this.removeButton = new System.Windows.Forms.Button();
            this.clearButton = new System.Windows.Forms.Button();
            this.loopCheck = new System.Windows.Forms.CheckBox();
            this.layersPanel = new System.Windows.Forms.Panel();
            this.LayerList = new System.Windows.Forms.ListBox();
            this.layersLabel = new System.Windows.Forms.Label();
            this.layerForm = new System.Windows.Forms.TableLayoutPanel();
            this.delayLabel = new System.Windows.Forms.Label();
            this.DelayEdit = new System.Windows.Forms.TextBox();
            this.opacityLabel = new System.Windows.Forms.Label();
            this.OpacityEdit = new System.Windows.Forms.TrackBar();
            this.visibleCheck = new System.Windows.Forms.CheckBox();
            this.layerButtons = new System.Windows.Forms.FlowLayoutPanel();
            this.addLayerButton = new System.Windows.Forms.Button();
            this.removeLayerButton = new System.Windows.Forms.Button();
            this.menuStrip.SuspendLayout();
            this.statusStrip.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.split)).BeginInit();
            this.split.Panel1.SuspendLayout();
            this.split.Panel2.SuspendLayout();
            this.split.SuspendLayout();
            this.playlistButtons.SuspendLayout();
            this.layersPanel.SuspendLayout();
            this.layerForm.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.OpacityEdit)).BeginInit();
            this.layerButtons.SuspendLayout();
            this.SuspendLayout();
            //
            // menuStrip
            //
            this.menuStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.mediaMenu,
            this.playbackMenu,
            this.rangesMenu,
            this.audioMenu,
            this.videoMenu,
            this.viewMenu});
            this.menuStrip.Location = new System.Drawing.Point(0, 0);
            this.menuStrip.Name = "menuStrip";
            this.menuStrip.Size = new System.Drawing.Size(1084, 24);
            this.menuStrip.TabIndex = 0;
            //
            // openMenuItem
            //
            this.openMenuItem.Name = "openMenuItem";
            this.openMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.O)));
            this.openMenuItem.Text = "&Open…";
            this.openMenuItem.Click += new System.EventHandler(this.Open_Click);
            //
            // addToPlaylistMenuItem
            //
            this.addToPlaylistMenuItem.Name = "addToPlaylistMenuItem";
            this.addToPlaylistMenuItem.Text = "&Add to playlist…";
            this.addToPlaylistMenuItem.Click += new System.EventHandler(this.AddToPlaylist_Click);
            //
            // addLayerMenuItem
            //
            this.addLayerMenuItem.Name = "addLayerMenuItem";
            this.addLayerMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.L)));
            this.addLayerMenuItem.Text = "Add as &layer…";
            this.addLayerMenuItem.Click += new System.EventHandler(this.AddLayer_Click);
            //
            // saveFrameMenuItem
            //
            this.saveFrameMenuItem.Name = "saveFrameMenuItem";
            this.saveFrameMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.S)));
            this.saveFrameMenuItem.Text = "Save &frame as…";
            this.saveFrameMenuItem.Click += new System.EventHandler(this.SaveFrame_Click);
            //
            // mediaSeparator
            //
            this.mediaSeparator.Name = "mediaSeparator";
            //
            // quitMenuItem
            //
            this.quitMenuItem.Name = "quitMenuItem";
            this.quitMenuItem.Text = "&Quit";
            this.quitMenuItem.Click += new System.EventHandler(this.Quit_Click);
            //
            // mediaMenu
            //
            this.mediaMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.openMenuItem,
            this.addToPlaylistMenuItem,
            this.addLayerMenuItem,
            this.saveFrameMenuItem,
            this.mediaSeparator,
            this.quitMenuItem});
            this.mediaMenu.Name = "mediaMenu";
            this.mediaMenu.Text = "&Media";
            //
            // playPauseMenuItem
            //
            this.playPauseMenuItem.Name = "playPauseMenuItem";
            this.playPauseMenuItem.Text = "Play / pause";
            this.playPauseMenuItem.Click += new System.EventHandler(this.PlayPause_Click);
            //
            // stopMenuItem
            //
            this.stopMenuItem.Name = "stopMenuItem";
            this.stopMenuItem.Text = "Stop";
            this.stopMenuItem.Click += new System.EventHandler(this.Stop_Click);
            //
            // nextFrameMenuItem
            //
            this.nextFrameMenuItem.Name = "nextFrameMenuItem";
            this.nextFrameMenuItem.Text = "Next frame";
            this.nextFrameMenuItem.Click += new System.EventHandler(this.NextFrame_Click);
            //
            // prevFrameMenuItem
            //
            this.prevFrameMenuItem.Name = "prevFrameMenuItem";
            this.prevFrameMenuItem.Text = "Previous frame";
            this.prevFrameMenuItem.Click += new System.EventHandler(this.PrevFrame_Click);
            //
            // playbackSeparator1
            //
            this.playbackSeparator1.Name = "playbackSeparator1";
            //
            // nextInPlaylistMenuItem
            //
            this.nextInPlaylistMenuItem.Name = "nextInPlaylistMenuItem";
            this.nextInPlaylistMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.PageDown)));
            this.nextInPlaylistMenuItem.Text = "Next in playlist";
            this.nextInPlaylistMenuItem.Click += new System.EventHandler(this.NextInPlaylist_Click);
            //
            // prevInPlaylistMenuItem
            //
            this.prevInPlaylistMenuItem.Name = "prevInPlaylistMenuItem";
            this.prevInPlaylistMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.PageUp)));
            this.prevInPlaylistMenuItem.Text = "Previous in playlist";
            this.prevInPlaylistMenuItem.Click += new System.EventHandler(this.PrevInPlaylist_Click);
            //
            // playbackSeparator2
            //
            this.playbackSeparator2.Name = "playbackSeparator2";
            //
            // speed0_25MenuItem
            //
            this.speed0_25MenuItem.Name = "speed0_25MenuItem";
            this.speed0_25MenuItem.Tag = "0.25";
            this.speed0_25MenuItem.Text = "0.25x";
            this.speed0_25MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed0_5MenuItem
            //
            this.speed0_5MenuItem.Name = "speed0_5MenuItem";
            this.speed0_5MenuItem.Tag = "0.5";
            this.speed0_5MenuItem.Text = "0.5x";
            this.speed0_5MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed0_75MenuItem
            //
            this.speed0_75MenuItem.Name = "speed0_75MenuItem";
            this.speed0_75MenuItem.Tag = "0.75";
            this.speed0_75MenuItem.Text = "0.75x";
            this.speed0_75MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed1MenuItem
            //
            this.speed1MenuItem.Checked = true;
            this.speed1MenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.speed1MenuItem.Name = "speed1MenuItem";
            this.speed1MenuItem.Tag = "1";
            this.speed1MenuItem.Text = "1x";
            this.speed1MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed1_25MenuItem
            //
            this.speed1_25MenuItem.Name = "speed1_25MenuItem";
            this.speed1_25MenuItem.Tag = "1.25";
            this.speed1_25MenuItem.Text = "1.25x";
            this.speed1_25MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed1_5MenuItem
            //
            this.speed1_5MenuItem.Name = "speed1_5MenuItem";
            this.speed1_5MenuItem.Tag = "1.5";
            this.speed1_5MenuItem.Text = "1.5x";
            this.speed1_5MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed2MenuItem
            //
            this.speed2MenuItem.Name = "speed2MenuItem";
            this.speed2MenuItem.Tag = "2";
            this.speed2MenuItem.Text = "2x";
            this.speed2MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed3MenuItem
            //
            this.speed3MenuItem.Name = "speed3MenuItem";
            this.speed3MenuItem.Tag = "3";
            this.speed3MenuItem.Text = "3x";
            this.speed3MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speed5MenuItem
            //
            this.speed5MenuItem.Name = "speed5MenuItem";
            this.speed5MenuItem.Tag = "5";
            this.speed5MenuItem.Text = "5x";
            this.speed5MenuItem.Click += new System.EventHandler(this.Speed_Click);
            //
            // speedMenu
            //
            this.speedMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.speed0_25MenuItem,
            this.speed0_5MenuItem,
            this.speed0_75MenuItem,
            this.speed1MenuItem,
            this.speed1_25MenuItem,
            this.speed1_5MenuItem,
            this.speed2MenuItem,
            this.speed3MenuItem,
            this.speed5MenuItem});
            this.speedMenu.Name = "speedMenu";
            this.speedMenu.Text = "&Speed";
            //
            // repeatMenuItem
            //
            this.repeatMenuItem.CheckOnClick = true;
            this.repeatMenuItem.Name = "repeatMenuItem";
            this.repeatMenuItem.Text = "&Repeat";
            this.repeatMenuItem.CheckedChanged += new System.EventHandler(this.Repeat_CheckedChanged);
            //
            // autoPlayMenuItem
            //
            this.autoPlayMenuItem.Checked = true;
            this.autoPlayMenuItem.CheckOnClick = true;
            this.autoPlayMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.autoPlayMenuItem.Name = "autoPlayMenuItem";
            this.autoPlayMenuItem.Text = "Start playing when loaded";
            this.autoPlayMenuItem.CheckedChanged += new System.EventHandler(this.AutoPlay_CheckedChanged);
            //
            // playbackMenu
            //
            this.playbackMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.playPauseMenuItem,
            this.stopMenuItem,
            this.nextFrameMenuItem,
            this.prevFrameMenuItem,
            this.playbackSeparator1,
            this.nextInPlaylistMenuItem,
            this.prevInPlaylistMenuItem,
            this.playbackSeparator2,
            this.speedMenu,
            this.repeatMenuItem,
            this.autoPlayMenuItem});
            this.playbackMenu.Name = "playbackMenu";
            this.playbackMenu.Text = "&Playback";
            //
            // markStartMenuItem
            //
            this.markStartMenuItem.Name = "markStartMenuItem";
            this.markStartMenuItem.Text = "Mark start (I)";
            this.markStartMenuItem.Click += new System.EventHandler(this.MarkStart_Click);
            //
            // markEndMenuItem
            //
            this.markEndMenuItem.Name = "markEndMenuItem";
            this.markEndMenuItem.Text = "Mark end (O)";
            this.markEndMenuItem.Click += new System.EventHandler(this.MarkEnd_Click);
            //
            // selectNextRangeMenuItem
            //
            this.selectNextRangeMenuItem.Name = "selectNextRangeMenuItem";
            this.selectNextRangeMenuItem.Text = "Select next (PgDn)";
            this.selectNextRangeMenuItem.Click += new System.EventHandler(this.SelectNextRange_Click);
            //
            // selectPrevRangeMenuItem
            //
            this.selectPrevRangeMenuItem.Name = "selectPrevRangeMenuItem";
            this.selectPrevRangeMenuItem.Text = "Select previous (PgUp)";
            this.selectPrevRangeMenuItem.Click += new System.EventHandler(this.SelectPrevRange_Click);
            //
            // deleteRangeMenuItem
            //
            this.deleteRangeMenuItem.Name = "deleteRangeMenuItem";
            this.deleteRangeMenuItem.Text = "Delete selected (Del)";
            this.deleteRangeMenuItem.Click += new System.EventHandler(this.DeleteRange_Click);
            //
            // clearRangesMenuItem
            //
            this.clearRangesMenuItem.Name = "clearRangesMenuItem";
            this.clearRangesMenuItem.Text = "Clear all";
            this.clearRangesMenuItem.Click += new System.EventHandler(this.ClearRanges_Click);
            //
            // rangesSeparator
            //
            this.rangesSeparator.Name = "rangesSeparator";
            //
            // playSelectedOnlyMenuItem
            //
            this.playSelectedOnlyMenuItem.CheckOnClick = true;
            this.playSelectedOnlyMenuItem.Name = "playSelectedOnlyMenuItem";
            this.playSelectedOnlyMenuItem.Text = "Play the selected range only";
            this.playSelectedOnlyMenuItem.CheckedChanged += new System.EventHandler(this.PlaySelectedOnly_CheckedChanged);
            //
            // rangesEnabledMenuItem
            //
            this.rangesEnabledMenuItem.Checked = true;
            this.rangesEnabledMenuItem.CheckOnClick = true;
            this.rangesEnabledMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.rangesEnabledMenuItem.Name = "rangesEnabledMenuItem";
            this.rangesEnabledMenuItem.Text = "Time ranges enabled";
            this.rangesEnabledMenuItem.CheckedChanged += new System.EventHandler(this.RangesEnabled_CheckedChanged);
            //
            // rangesMenu
            //
            this.rangesMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.markStartMenuItem,
            this.markEndMenuItem,
            this.selectNextRangeMenuItem,
            this.selectPrevRangeMenuItem,
            this.deleteRangeMenuItem,
            this.clearRangesMenuItem,
            this.rangesSeparator,
            this.playSelectedOnlyMenuItem,
            this.rangesEnabledMenuItem});
            this.rangesMenu.Name = "rangesMenu";
            this.rangesMenu.Text = "&Time ranges";
            //
            // muteMenuItem
            //
            this.muteMenuItem.CheckOnClick = true;
            this.muteMenuItem.Name = "muteMenuItem";
            this.muteMenuItem.Text = "&Mute";
            this.muteMenuItem.CheckedChanged += new System.EventHandler(this.Mute_CheckedChanged);
            //
            // volumeUpMenuItem
            //
            this.volumeUpMenuItem.Name = "volumeUpMenuItem";
            this.volumeUpMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.Up)));
            this.volumeUpMenuItem.Text = "Volume up";
            this.volumeUpMenuItem.Click += new System.EventHandler(this.VolumeUp_Click);
            //
            // volumeDownMenuItem
            //
            this.volumeDownMenuItem.Name = "volumeDownMenuItem";
            this.volumeDownMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.Down)));
            this.volumeDownMenuItem.Text = "Volume down";
            this.volumeDownMenuItem.Click += new System.EventHandler(this.VolumeDown_Click);
            //
            // audioMenu
            //
            this.audioMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.muteMenuItem,
            this.volumeUpMenuItem,
            this.volumeDownMenuItem});
            this.audioMenu.Name = "audioMenu";
            this.audioMenu.Text = "&Audio";
            //
            // stillMenuItem
            //
            this.stillMenuItem.Checked = true;
            this.stillMenuItem.CheckOnClick = true;
            this.stillMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.stillMenuItem.Name = "stillMenuItem";
            this.stillMenuItem.Text = "Enhanced &still frame (paused)";
            this.stillMenuItem.CheckedChanged += new System.EventHandler(this.Still_CheckedChanged);
            //
            // effectsMenuItem
            //
            this.effectsMenuItem.Name = "effectsMenuItem";
            this.effectsMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.E)));
            this.effectsMenuItem.Text = "&Effects…";
            this.effectsMenuItem.Click += new System.EventHandler(this.Effects_Click);
            //
            // rotateMenuItem
            //
            this.rotateMenuItem.Name = "rotateMenuItem";
            this.rotateMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.R)));
            this.rotateMenuItem.Text = "Rotate 90°";
            this.rotateMenuItem.Click += new System.EventHandler(this.Rotate_Click);
            //
            // videoSeparator
            //
            this.videoSeparator.Name = "videoSeparator";
            //
            // hardwareOffMenuItem
            //
            this.hardwareOffMenuItem.Checked = true;
            this.hardwareOffMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.hardwareOffMenuItem.Name = "hardwareOffMenuItem";
            this.hardwareOffMenuItem.Text = "Hardware decoding: off (CPU)";
            this.hardwareOffMenuItem.Click += new System.EventHandler(this.HardwareOff_Click);
            //
            // hardwareAutoMenuItem
            //
            this.hardwareAutoMenuItem.Name = "hardwareAutoMenuItem";
            this.hardwareAutoMenuItem.Text = "Hardware decoding: automatic (GPU)";
            this.hardwareAutoMenuItem.Click += new System.EventHandler(this.HardwareAuto_Click);
            //
            // videoMenu
            //
            this.videoMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.stillMenuItem,
            this.effectsMenuItem,
            this.rotateMenuItem,
            this.videoSeparator,
            this.hardwareOffMenuItem,
            this.hardwareAutoMenuItem});
            this.videoMenu.Name = "videoMenu";
            this.videoMenu.Text = "&Video";
            //
            // fullscreenMenuItem
            //
            this.fullscreenMenuItem.Name = "fullscreenMenuItem";
            this.fullscreenMenuItem.ShortcutKeys = System.Windows.Forms.Keys.F11;
            this.fullscreenMenuItem.Text = "&Fullscreen";
            this.fullscreenMenuItem.Click += new System.EventHandler(this.Fullscreen_Click);
            //
            // fitMenuItem
            //
            this.fitMenuItem.Name = "fitMenuItem";
            this.fitMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.D0)));
            this.fitMenuItem.Text = "Fit";
            this.fitMenuItem.Click += new System.EventHandler(this.Fit_Click);
            //
            // originalMenuItem
            //
            this.originalMenuItem.Name = "originalMenuItem";
            this.originalMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.D1)));
            this.originalMenuItem.Text = "Original size";
            this.originalMenuItem.Click += new System.EventHandler(this.Original_Click);
            //
            // viewSeparator
            //
            this.viewSeparator.Name = "viewSeparator";
            //
            // builtinPanelMenuItem
            //
            this.builtinPanelMenuItem.Checked = true;
            this.builtinPanelMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.builtinPanelMenuItem.Name = "builtinPanelMenuItem";
            this.builtinPanelMenuItem.Text = "Built-in control panel";
            this.builtinPanelMenuItem.Click += new System.EventHandler(this.BuiltinPanel_Click);
            //
            // ownPanelMenuItem
            //
            this.ownPanelMenuItem.Name = "ownPanelMenuItem";
            this.ownPanelMenuItem.Text = "Own control panel (WinForms controls)";
            this.ownPanelMenuItem.Click += new System.EventHandler(this.OwnPanel_Click);
            //
            // hoverPreviewMenuItem
            //
            this.hoverPreviewMenuItem.Checked = true;
            this.hoverPreviewMenuItem.CheckOnClick = true;
            this.hoverPreviewMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.hoverPreviewMenuItem.Name = "hoverPreviewMenuItem";
            this.hoverPreviewMenuItem.Text = "Timeline preview on hover";
            this.hoverPreviewMenuItem.CheckedChanged += new System.EventHandler(this.HoverPreview_CheckedChanged);
            //
            // minimapMenuItem
            //
            this.minimapMenuItem.CheckOnClick = true;
            this.minimapMenuItem.Name = "minimapMenuItem";
            this.minimapMenuItem.Text = "Minimap";
            this.minimapMenuItem.CheckedChanged += new System.EventHandler(this.Minimap_CheckedChanged);
            //
            // viewMenu
            //
            this.viewMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.fullscreenMenuItem,
            this.fitMenuItem,
            this.originalMenuItem,
            this.viewSeparator,
            this.builtinPanelMenuItem,
            this.ownPanelMenuItem,
            this.hoverPreviewMenuItem,
            this.minimapMenuItem});
            this.viewMenu.Name = "viewMenu";
            this.viewMenu.Text = "V&iew";
            //
            // statusStrip
            //
            this.statusStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.statusLabel});
            this.statusStrip.Location = new System.Drawing.Point(0, 639);
            this.statusStrip.Name = "statusStrip";
            this.statusStrip.Size = new System.Drawing.Size(1084, 22);
            this.statusStrip.TabIndex = 2;
            //
            // statusLabel
            //
            this.statusLabel.Name = "statusLabel";
            this.statusLabel.Size = new System.Drawing.Size(0, 17);
            //
            // split
            //
            this.split.Dock = System.Windows.Forms.DockStyle.Fill;
            this.split.FixedPanel = System.Windows.Forms.FixedPanel.Panel2;
            this.split.Location = new System.Drawing.Point(0, 24);
            this.split.Name = "split";
            //
            // split.Panel1
            //
            this.split.Panel1.Controls.Add(this.View);
            //
            // split.Panel2
            //
            this.split.Panel2.Controls.Add(this.playlist);
            this.split.Panel2.Controls.Add(this.playlistButtons);
            this.split.Panel2.Controls.Add(this.loopCheck);
            this.split.Panel2.Controls.Add(this.layersPanel);
            this.split.Size = new System.Drawing.Size(1084, 615);
            this.split.SplitterDistance = 820;
            this.split.TabIndex = 1;
            //
            // View
            //
            this.View.AutoFit = true;
            this.View.Dock = System.Windows.Forms.DockStyle.Fill;
            this.View.DoubleClickAction = Lmb.DoubleClickAction.Fullscreen;
            this.View.Location = new System.Drawing.Point(0, 0);
            this.View.Name = "View";
            this.View.Size = new System.Drawing.Size(820, 615);
            this.View.TabIndex = 0;
            //
            // playlist
            //
            this.playlist.Dock = System.Windows.Forms.DockStyle.Fill;
            this.playlist.IntegralHeight = false;
            this.playlist.Location = new System.Drawing.Point(0, 0);
            this.playlist.Name = "playlist";
            this.playlist.Size = new System.Drawing.Size(260, 293);
            this.playlist.TabIndex = 0;
            this.playlist.DoubleClick += new System.EventHandler(this.Playlist_DoubleClick);
            //
            // playlistButtons
            //
            this.playlistButtons.AutoSize = true;
            this.playlistButtons.Controls.Add(this.addButton);
            this.playlistButtons.Controls.Add(this.removeButton);
            this.playlistButtons.Controls.Add(this.clearButton);
            this.playlistButtons.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.playlistButtons.Name = "playlistButtons";
            this.playlistButtons.TabIndex = 1;
            //
            // addButton
            //
            this.addButton.AutoSize = true;
            this.addButton.Name = "addButton";
            this.addButton.TabIndex = 0;
            this.addButton.Text = "Add…";
            this.addButton.Click += new System.EventHandler(this.AddToPlaylist_Click);
            //
            // removeButton
            //
            this.removeButton.AutoSize = true;
            this.removeButton.Name = "removeButton";
            this.removeButton.TabIndex = 1;
            this.removeButton.Text = "Remove";
            this.removeButton.Click += new System.EventHandler(this.RemoveFromPlaylist_Click);
            //
            // clearButton
            //
            this.clearButton.AutoSize = true;
            this.clearButton.Name = "clearButton";
            this.clearButton.TabIndex = 2;
            this.clearButton.Text = "Clear";
            this.clearButton.Click += new System.EventHandler(this.ClearPlaylist_Click);
            //
            // loopCheck
            //
            this.loopCheck.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.loopCheck.Name = "loopCheck";
            this.loopCheck.TabIndex = 2;
            this.loopCheck.Text = "Loop the playlist";
            //
            // layersPanel
            //
            this.layersPanel.Controls.Add(this.LayerList);
            this.layersPanel.Controls.Add(this.layersLabel);
            this.layersPanel.Controls.Add(this.layerForm);
            this.layersPanel.Controls.Add(this.layerButtons);
            this.layersPanel.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.layersPanel.Name = "layersPanel";
            this.layersPanel.Padding = new System.Windows.Forms.Padding(0, 8, 0, 0);
            this.layersPanel.Size = new System.Drawing.Size(260, 260);
            this.layersPanel.TabIndex = 3;
            //
            // LayerList
            //
            this.LayerList.Dock = System.Windows.Forms.DockStyle.Fill;
            this.LayerList.IntegralHeight = false;
            this.LayerList.Name = "LayerList";
            this.LayerList.TabIndex = 0;
            this.LayerList.SelectedIndexChanged += new System.EventHandler(this.LayerList_SelectedIndexChanged);
            //
            // layersLabel
            //
            this.layersLabel.AutoSize = true;
            this.layersLabel.Dock = System.Windows.Forms.DockStyle.Top;
            this.layersLabel.Name = "layersLabel";
            this.layersLabel.TabIndex = 1;
            this.layersLabel.Text = "Layers (top first)";
            //
            // layerForm
            //
            this.layerForm.AutoSize = true;
            this.layerForm.ColumnCount = 2;
            this.layerForm.ColumnStyles.Add(new System.Windows.Forms.ColumnStyle());
            this.layerForm.ColumnStyles.Add(new System.Windows.Forms.ColumnStyle());
            this.layerForm.Controls.Add(this.delayLabel, 0, 0);
            this.layerForm.Controls.Add(this.DelayEdit, 1, 0);
            this.layerForm.Controls.Add(this.opacityLabel, 0, 1);
            this.layerForm.Controls.Add(this.OpacityEdit, 1, 1);
            this.layerForm.Controls.Add(this.visibleCheck, 1, 2);
            this.layerForm.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.layerForm.Name = "layerForm";
            this.layerForm.RowCount = 3;
            this.layerForm.RowStyles.Add(new System.Windows.Forms.RowStyle());
            this.layerForm.RowStyles.Add(new System.Windows.Forms.RowStyle());
            this.layerForm.RowStyles.Add(new System.Windows.Forms.RowStyle());
            this.layerForm.TabIndex = 2;
            //
            // delayLabel
            //
            this.delayLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.delayLabel.AutoSize = true;
            this.delayLabel.Name = "delayLabel";
            this.delayLabel.TabIndex = 0;
            this.delayLabel.Text = "Starts after (s)";
            //
            // DelayEdit
            //
            this.DelayEdit.Name = "DelayEdit";
            this.DelayEdit.Size = new System.Drawing.Size(80, 23);
            this.DelayEdit.TabIndex = 1;
            this.DelayEdit.TextChanged += new System.EventHandler(this.DelayEdit_TextChanged);
            //
            // opacityLabel
            //
            this.opacityLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.opacityLabel.AutoSize = true;
            this.opacityLabel.Name = "opacityLabel";
            this.opacityLabel.TabIndex = 2;
            this.opacityLabel.Text = "Opacity";
            //
            // OpacityEdit
            //
            this.OpacityEdit.Maximum = 100;
            this.OpacityEdit.Name = "OpacityEdit";
            this.OpacityEdit.Size = new System.Drawing.Size(130, 45);
            this.OpacityEdit.TabIndex = 3;
            this.OpacityEdit.TickStyle = System.Windows.Forms.TickStyle.None;
            this.OpacityEdit.ValueChanged += new System.EventHandler(this.OpacityEdit_ValueChanged);
            //
            // visibleCheck
            //
            this.visibleCheck.AutoSize = true;
            this.visibleCheck.Name = "visibleCheck";
            this.visibleCheck.TabIndex = 4;
            this.visibleCheck.Text = "Visible";
            this.visibleCheck.CheckedChanged += new System.EventHandler(this.VisibleCheck_CheckedChanged);
            //
            // layerButtons
            //
            this.layerButtons.AutoSize = true;
            this.layerButtons.Controls.Add(this.addLayerButton);
            this.layerButtons.Controls.Add(this.removeLayerButton);
            this.layerButtons.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.layerButtons.Name = "layerButtons";
            this.layerButtons.TabIndex = 3;
            //
            // addLayerButton
            //
            this.addLayerButton.AutoSize = true;
            this.addLayerButton.Name = "addLayerButton";
            this.addLayerButton.TabIndex = 0;
            this.addLayerButton.Text = "Add as layer…";
            this.addLayerButton.Click += new System.EventHandler(this.AddLayer_Click);
            //
            // removeLayerButton
            //
            this.removeLayerButton.AutoSize = true;
            this.removeLayerButton.Name = "removeLayerButton";
            this.removeLayerButton.TabIndex = 1;
            this.removeLayerButton.Text = "Remove";
            this.removeLayerButton.Click += new System.EventHandler(this.RemoveLayer_Click);
            //
            // PlayerForm
            //
            this.AllowDrop = true;
            this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
            this.ClientSize = new System.Drawing.Size(1084, 661);
            this.Controls.Add(this.split);
            this.Controls.Add(this.statusStrip);
            this.Controls.Add(this.menuStrip);
            this.MainMenuStrip = this.menuStrip;
            this.Name = "PlayerForm";
            this.Text = "LoupeMediaBox Media Player";
            this.Load += new System.EventHandler(this.PlayerForm_Load);
            this.DragDrop += new System.Windows.Forms.DragEventHandler(this.PlayerForm_DragDrop);
            this.DragEnter += new System.Windows.Forms.DragEventHandler(this.PlayerForm_DragEnter);
            this.menuStrip.ResumeLayout(false);
            this.menuStrip.PerformLayout();
            this.statusStrip.ResumeLayout(false);
            this.statusStrip.PerformLayout();
            this.split.Panel1.ResumeLayout(false);
            this.split.Panel2.ResumeLayout(false);
            this.split.Panel2.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.split)).EndInit();
            this.split.ResumeLayout(false);
            this.playlistButtons.ResumeLayout(false);
            this.playlistButtons.PerformLayout();
            this.layersPanel.ResumeLayout(false);
            this.layersPanel.PerformLayout();
            this.layerForm.ResumeLayout(false);
            this.layerForm.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.OpacityEdit)).EndInit();
            this.layerButtons.ResumeLayout(false);
            this.layerButtons.PerformLayout();
            this.ResumeLayout(false);
            this.PerformLayout();
        }

        #endregion

        private System.Windows.Forms.MenuStrip menuStrip;
        private System.Windows.Forms.StatusStrip statusStrip;
        private System.Windows.Forms.ToolStripStatusLabel statusLabel;
        private System.Windows.Forms.SplitContainer split;
        public Lmb.WinForms.LoupeMediaBoxControl View;
        private System.Windows.Forms.ListBox playlist;
        private System.Windows.Forms.FlowLayoutPanel playlistButtons;
        private System.Windows.Forms.Button addButton;
        private System.Windows.Forms.Button removeButton;
        private System.Windows.Forms.Button clearButton;
        private System.Windows.Forms.CheckBox loopCheck;
        private System.Windows.Forms.Panel layersPanel;
        public System.Windows.Forms.ListBox LayerList;
        private System.Windows.Forms.Label layersLabel;
        private System.Windows.Forms.TableLayoutPanel layerForm;
        private System.Windows.Forms.Label delayLabel;
        public System.Windows.Forms.TextBox DelayEdit;
        private System.Windows.Forms.Label opacityLabel;
        public System.Windows.Forms.TrackBar OpacityEdit;
        private System.Windows.Forms.CheckBox visibleCheck;
        private System.Windows.Forms.FlowLayoutPanel layerButtons;
        private System.Windows.Forms.Button addLayerButton;
        private System.Windows.Forms.Button removeLayerButton;
        private System.Windows.Forms.ToolStripMenuItem mediaMenu;
        private System.Windows.Forms.ToolStripMenuItem openMenuItem;
        private System.Windows.Forms.ToolStripMenuItem addToPlaylistMenuItem;
        private System.Windows.Forms.ToolStripMenuItem addLayerMenuItem;
        private System.Windows.Forms.ToolStripMenuItem saveFrameMenuItem;
        private System.Windows.Forms.ToolStripSeparator mediaSeparator;
        private System.Windows.Forms.ToolStripMenuItem quitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem playbackMenu;
        private System.Windows.Forms.ToolStripMenuItem playPauseMenuItem;
        private System.Windows.Forms.ToolStripMenuItem stopMenuItem;
        private System.Windows.Forms.ToolStripMenuItem nextFrameMenuItem;
        private System.Windows.Forms.ToolStripMenuItem prevFrameMenuItem;
        private System.Windows.Forms.ToolStripSeparator playbackSeparator1;
        private System.Windows.Forms.ToolStripMenuItem nextInPlaylistMenuItem;
        private System.Windows.Forms.ToolStripMenuItem prevInPlaylistMenuItem;
        private System.Windows.Forms.ToolStripSeparator playbackSeparator2;
        private System.Windows.Forms.ToolStripMenuItem speedMenu;
        private System.Windows.Forms.ToolStripMenuItem speed0_25MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed0_5MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed0_75MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed1MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed1_25MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed1_5MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed2MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed3MenuItem;
        private System.Windows.Forms.ToolStripMenuItem speed5MenuItem;
        private System.Windows.Forms.ToolStripMenuItem repeatMenuItem;
        private System.Windows.Forms.ToolStripMenuItem autoPlayMenuItem;
        private System.Windows.Forms.ToolStripMenuItem rangesMenu;
        private System.Windows.Forms.ToolStripMenuItem markStartMenuItem;
        private System.Windows.Forms.ToolStripMenuItem markEndMenuItem;
        private System.Windows.Forms.ToolStripMenuItem selectNextRangeMenuItem;
        private System.Windows.Forms.ToolStripMenuItem selectPrevRangeMenuItem;
        private System.Windows.Forms.ToolStripMenuItem deleteRangeMenuItem;
        private System.Windows.Forms.ToolStripMenuItem clearRangesMenuItem;
        private System.Windows.Forms.ToolStripSeparator rangesSeparator;
        private System.Windows.Forms.ToolStripMenuItem playSelectedOnlyMenuItem;
        private System.Windows.Forms.ToolStripMenuItem rangesEnabledMenuItem;
        private System.Windows.Forms.ToolStripMenuItem audioMenu;
        private System.Windows.Forms.ToolStripMenuItem muteMenuItem;
        private System.Windows.Forms.ToolStripMenuItem volumeUpMenuItem;
        private System.Windows.Forms.ToolStripMenuItem volumeDownMenuItem;
        private System.Windows.Forms.ToolStripMenuItem videoMenu;
        private System.Windows.Forms.ToolStripMenuItem stillMenuItem;
        private System.Windows.Forms.ToolStripMenuItem effectsMenuItem;
        private System.Windows.Forms.ToolStripMenuItem rotateMenuItem;
        private System.Windows.Forms.ToolStripSeparator videoSeparator;
        private System.Windows.Forms.ToolStripMenuItem hardwareOffMenuItem;
        private System.Windows.Forms.ToolStripMenuItem hardwareAutoMenuItem;
        private System.Windows.Forms.ToolStripMenuItem viewMenu;
        private System.Windows.Forms.ToolStripMenuItem fullscreenMenuItem;
        private System.Windows.Forms.ToolStripMenuItem fitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem originalMenuItem;
        private System.Windows.Forms.ToolStripSeparator viewSeparator;
        private System.Windows.Forms.ToolStripMenuItem builtinPanelMenuItem;
        private System.Windows.Forms.ToolStripMenuItem ownPanelMenuItem;
        private System.Windows.Forms.ToolStripMenuItem hoverPreviewMenuItem;
        private System.Windows.Forms.ToolStripMenuItem minimapMenuItem;
    }
}
