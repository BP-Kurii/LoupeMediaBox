#nullable disable

namespace Lmb.Demo.MaskPaint
{
    partial class MaskPaintForm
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
            this.fileMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.openImageMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.loadMaskMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.saveMaskMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.saveOverlayMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.fileSeparator = new System.Windows.Forms.ToolStripSeparator();
            this.quitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.editMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.undoMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.redoMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.smallerBrushMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.largerBrushMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.selectMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.viewMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.fitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.originalMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.pixelGridMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.statusStrip = new System.Windows.Forms.StatusStrip();
            this.statusLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.View = new Lmb.WinForms.LoupeMediaBoxControl();
            this.toolPanel = new System.Windows.Forms.FlowLayoutPanel();
            this.handRadio = new System.Windows.Forms.RadioButton();
            this.brushRadio = new System.Windows.Forms.RadioButton();
            this.eraserRadio = new System.Windows.Forms.RadioButton();
            this.fillRadio = new System.Windows.Forms.RadioButton();
            this.selectRectRadio = new System.Windows.Forms.RadioButton();
            this.selectEllipseRadio = new System.Windows.Forms.RadioButton();
            this.selectLassoRadio = new System.Windows.Forms.RadioButton();
            this.selectWandRadio = new System.Windows.Forms.RadioButton();
            this.classesLabel = new System.Windows.Forms.Label();
            this.classList = new System.Windows.Forms.ListBox();
            this.radiusLabel = new System.Windows.Forms.Label();
            this.radiusTrack = new System.Windows.Forms.TrackBar();
            this.toleranceLabel = new System.Windows.Forms.Label();
            this.toleranceTrack = new System.Windows.Forms.TrackBar();
            this.opacityLabel = new System.Windows.Forms.Label();
            this.opacityTrack = new System.Windows.Forms.TrackBar();
            this.showMaskCheck = new System.Windows.Forms.CheckBox();
            this.menuStrip.SuspendLayout();
            this.statusStrip.SuspendLayout();
            this.toolPanel.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.radiusTrack)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.toleranceTrack)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.opacityTrack)).BeginInit();
            this.SuspendLayout();
            //
            // menuStrip
            //
            this.menuStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.fileMenu,
            this.editMenu,
            this.selectMenu,
            this.viewMenu});
            this.menuStrip.Location = new System.Drawing.Point(0, 0);
            this.menuStrip.Name = "menuStrip";
            this.menuStrip.Size = new System.Drawing.Size(1184, 24);
            this.menuStrip.TabIndex = 0;
            //
            // fileMenu
            //
            this.fileMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.openImageMenuItem,
            this.loadMaskMenuItem,
            this.saveMaskMenuItem,
            this.saveOverlayMenuItem,
            this.fileSeparator,
            this.quitMenuItem});
            this.fileMenu.Name = "fileMenu";
            this.fileMenu.Text = "&File";
            //
            // openImageMenuItem
            //
            this.openImageMenuItem.Name = "openImageMenuItem";
            this.openImageMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.O)));
            this.openImageMenuItem.Text = "&Open image…";
            this.openImageMenuItem.Click += new System.EventHandler(this.OpenImage_Click);
            //
            // loadMaskMenuItem
            //
            this.loadMaskMenuItem.Name = "loadMaskMenuItem";
            this.loadMaskMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.L)));
            this.loadMaskMenuItem.Text = "&Load mask…";
            this.loadMaskMenuItem.Click += new System.EventHandler(this.LoadMask_Click);
            //
            // saveMaskMenuItem
            //
            this.saveMaskMenuItem.Name = "saveMaskMenuItem";
            this.saveMaskMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.S)));
            this.saveMaskMenuItem.Text = "&Save mask…";
            this.saveMaskMenuItem.Click += new System.EventHandler(this.SaveMask_Click);
            //
            // saveOverlayMenuItem
            //
            this.saveOverlayMenuItem.Name = "saveOverlayMenuItem";
            this.saveOverlayMenuItem.Text = "Save the colored &overlay…";
            this.saveOverlayMenuItem.Click += new System.EventHandler(this.SaveOverlay_Click);
            //
            // fileSeparator
            //
            this.fileSeparator.Name = "fileSeparator";
            //
            // quitMenuItem
            //
            this.quitMenuItem.Name = "quitMenuItem";
            this.quitMenuItem.Text = "&Quit";
            this.quitMenuItem.Click += new System.EventHandler(this.Quit_Click);
            //
            // editMenu
            //
            this.editMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.undoMenuItem,
            this.redoMenuItem,
            this.smallerBrushMenuItem,
            this.largerBrushMenuItem});
            this.editMenu.Name = "editMenu";
            this.editMenu.Text = "&Edit";
            //
            // undoMenuItem
            //
            this.undoMenuItem.Name = "undoMenuItem";
            this.undoMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.Z)));
            this.undoMenuItem.Text = "&Undo";
            this.undoMenuItem.Click += new System.EventHandler(this.Undo_Click);
            //
            // redoMenuItem
            //
            this.redoMenuItem.Name = "redoMenuItem";
            this.redoMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.Y)));
            this.redoMenuItem.Text = "&Redo";
            this.redoMenuItem.Click += new System.EventHandler(this.Redo_Click);
            //
            // smallerBrushMenuItem
            //
            this.smallerBrushMenuItem.Name = "smallerBrushMenuItem";
            this.smallerBrushMenuItem.ShortcutKeyDisplayString = "[";
            this.smallerBrushMenuItem.Text = "Smaller brush";
            this.smallerBrushMenuItem.Click += new System.EventHandler(this.SmallerBrush_Click);
            //
            // largerBrushMenuItem
            //
            this.largerBrushMenuItem.Name = "largerBrushMenuItem";
            this.largerBrushMenuItem.ShortcutKeyDisplayString = "]";
            this.largerBrushMenuItem.Text = "Larger brush";
            this.largerBrushMenuItem.Click += new System.EventHandler(this.LargerBrush_Click);
            //
            // selectMenu
            //
            this.selectMenu.Name = "selectMenu";
            this.selectMenu.Text = "&Select";
            //
            // viewMenu
            //
            this.viewMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.fitMenuItem,
            this.originalMenuItem,
            this.pixelGridMenuItem});
            this.viewMenu.Name = "viewMenu";
            this.viewMenu.Text = "&View";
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
            this.originalMenuItem.Text = "100 %";
            this.originalMenuItem.Click += new System.EventHandler(this.Original_Click);
            //
            // pixelGridMenuItem
            //
            this.pixelGridMenuItem.Checked = true;
            this.pixelGridMenuItem.CheckOnClick = true;
            this.pixelGridMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.pixelGridMenuItem.Name = "pixelGridMenuItem";
            this.pixelGridMenuItem.Text = "Pixel grid";
            this.pixelGridMenuItem.CheckedChanged += new System.EventHandler(this.PixelGrid_CheckedChanged);
            //
            // statusStrip
            //
            this.statusStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.statusLabel});
            this.statusStrip.Location = new System.Drawing.Point(0, 739);
            this.statusStrip.Name = "statusStrip";
            this.statusStrip.Size = new System.Drawing.Size(1184, 22);
            this.statusStrip.TabIndex = 3;
            //
            // statusLabel
            //
            this.statusLabel.Name = "statusLabel";
            this.statusLabel.Size = new System.Drawing.Size(0, 17);
            //
            // View
            //
            this.View.Dock = System.Windows.Forms.DockStyle.Fill;
            this.View.EditingEnabled = true;
            this.View.Interpolation = Lmb.Interpolation.Nearest;
            this.View.Location = new System.Drawing.Point(0, 24);
            this.View.Name = "View";
            this.View.PixelGrid = true;
            this.View.Size = new System.Drawing.Size(964, 715);
            this.View.TabIndex = 1;
            //
            // toolPanel
            //
            this.toolPanel.BackColor = System.Drawing.SystemColors.Control;
            this.toolPanel.Controls.Add(this.handRadio);
            this.toolPanel.Controls.Add(this.brushRadio);
            this.toolPanel.Controls.Add(this.eraserRadio);
            this.toolPanel.Controls.Add(this.fillRadio);
            this.toolPanel.Controls.Add(this.selectRectRadio);
            this.toolPanel.Controls.Add(this.selectEllipseRadio);
            this.toolPanel.Controls.Add(this.selectLassoRadio);
            this.toolPanel.Controls.Add(this.selectWandRadio);
            this.toolPanel.Controls.Add(this.classesLabel);
            this.toolPanel.Controls.Add(this.classList);
            this.toolPanel.Controls.Add(this.radiusLabel);
            this.toolPanel.Controls.Add(this.radiusTrack);
            this.toolPanel.Controls.Add(this.toleranceLabel);
            this.toolPanel.Controls.Add(this.toleranceTrack);
            this.toolPanel.Controls.Add(this.opacityLabel);
            this.toolPanel.Controls.Add(this.opacityTrack);
            this.toolPanel.Controls.Add(this.showMaskCheck);
            this.toolPanel.Dock = System.Windows.Forms.DockStyle.Right;
            this.toolPanel.FlowDirection = System.Windows.Forms.FlowDirection.TopDown;
            this.toolPanel.Location = new System.Drawing.Point(964, 24);
            this.toolPanel.Name = "toolPanel";
            this.toolPanel.Padding = new System.Windows.Forms.Padding(6);
            this.toolPanel.Size = new System.Drawing.Size(220, 715);
            this.toolPanel.TabIndex = 2;
            this.toolPanel.WrapContents = false;
            //
            // handRadio
            //
            this.handRadio.AutoSize = true;
            this.handRadio.Name = "handRadio";
            this.handRadio.TabIndex = 0;
            this.handRadio.Text = "Hand (pan)";
            //
            // brushRadio
            //
            this.brushRadio.AutoSize = true;
            this.brushRadio.Name = "brushRadio";
            this.brushRadio.TabIndex = 1;
            this.brushRadio.Text = "Brush (pixel-exact)";
            //
            // eraserRadio
            //
            this.eraserRadio.AutoSize = true;
            this.eraserRadio.Name = "eraserRadio";
            this.eraserRadio.TabIndex = 2;
            this.eraserRadio.Text = "Eraser";
            //
            // fillRadio
            //
            this.fillRadio.AutoSize = true;
            this.fillRadio.Name = "fillRadio";
            this.fillRadio.TabIndex = 3;
            this.fillRadio.Text = "Fill (by color)";
            //
            // selectRectRadio
            //
            this.selectRectRadio.AutoSize = true;
            this.selectRectRadio.Name = "selectRectRadio";
            this.selectRectRadio.TabIndex = 4;
            this.selectRectRadio.Text = "Select: rectangle";
            //
            // selectEllipseRadio
            //
            this.selectEllipseRadio.AutoSize = true;
            this.selectEllipseRadio.Name = "selectEllipseRadio";
            this.selectEllipseRadio.TabIndex = 5;
            this.selectEllipseRadio.Text = "Select: ellipse";
            //
            // selectLassoRadio
            //
            this.selectLassoRadio.AutoSize = true;
            this.selectLassoRadio.Name = "selectLassoRadio";
            this.selectLassoRadio.TabIndex = 6;
            this.selectLassoRadio.Text = "Select: lasso";
            //
            // selectWandRadio
            //
            this.selectWandRadio.AutoSize = true;
            this.selectWandRadio.Name = "selectWandRadio";
            this.selectWandRadio.TabIndex = 7;
            this.selectWandRadio.Text = "Select: magic wand (by color)";
            //
            // classesLabel
            //
            this.classesLabel.AutoSize = true;
            this.classesLabel.Name = "classesLabel";
            this.classesLabel.TabIndex = 8;
            this.classesLabel.Text = "Classes";
            //
            // classList
            //
            this.classList.DrawMode = System.Windows.Forms.DrawMode.OwnerDrawFixed;
            this.classList.Name = "classList";
            this.classList.Size = new System.Drawing.Size(190, 170);
            this.classList.TabIndex = 9;
            this.classList.DrawItem += new System.Windows.Forms.DrawItemEventHandler(this.ClassList_DrawItem);
            this.classList.SelectedIndexChanged += new System.EventHandler(this.ClassList_SelectedIndexChanged);
            //
            // radiusLabel
            //
            this.radiusLabel.AutoSize = true;
            this.radiusLabel.Name = "radiusLabel";
            this.radiusLabel.TabIndex = 10;
            this.radiusLabel.Text = "Brush radius (px)";
            //
            // radiusTrack
            //
            this.radiusTrack.Maximum = 100;
            this.radiusTrack.Name = "radiusTrack";
            this.radiusTrack.Size = new System.Drawing.Size(190, 45);
            this.radiusTrack.TabIndex = 11;
            this.radiusTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.radiusTrack.Scroll += new System.EventHandler(this.RadiusTrack_Scroll);
            //
            // toleranceLabel
            //
            this.toleranceLabel.AutoSize = true;
            this.toleranceLabel.Name = "toleranceLabel";
            this.toleranceLabel.TabIndex = 12;
            this.toleranceLabel.Text = "Fill tolerance";
            //
            // toleranceTrack
            //
            this.toleranceTrack.Maximum = 255;
            this.toleranceTrack.Name = "toleranceTrack";
            this.toleranceTrack.Size = new System.Drawing.Size(190, 45);
            this.toleranceTrack.TabIndex = 13;
            this.toleranceTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.toleranceTrack.Scroll += new System.EventHandler(this.ToleranceTrack_Scroll);
            //
            // opacityLabel
            //
            this.opacityLabel.AutoSize = true;
            this.opacityLabel.Name = "opacityLabel";
            this.opacityLabel.TabIndex = 14;
            this.opacityLabel.Text = "Mask opacity %";
            //
            // opacityTrack
            //
            this.opacityTrack.Maximum = 100;
            this.opacityTrack.Name = "opacityTrack";
            this.opacityTrack.Size = new System.Drawing.Size(190, 45);
            this.opacityTrack.TabIndex = 15;
            this.opacityTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.opacityTrack.Value = 60;
            this.opacityTrack.Scroll += new System.EventHandler(this.OpacityTrack_Scroll);
            //
            // showMaskCheck
            //
            this.showMaskCheck.AutoSize = true;
            this.showMaskCheck.Checked = true;
            this.showMaskCheck.CheckState = System.Windows.Forms.CheckState.Checked;
            this.showMaskCheck.Name = "showMaskCheck";
            this.showMaskCheck.TabIndex = 16;
            this.showMaskCheck.Text = "Show the mask";
            this.showMaskCheck.CheckedChanged += new System.EventHandler(this.ShowMask_CheckedChanged);
            //
            // MaskPaintForm
            //
            this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
            this.ClientSize = new System.Drawing.Size(1184, 761);
            this.Controls.Add(this.View);
            this.Controls.Add(this.toolPanel);
            this.Controls.Add(this.statusStrip);
            this.Controls.Add(this.menuStrip);
            this.KeyPreview = true;
            this.MainMenuStrip = this.menuStrip;
            this.Name = "MaskPaintForm";
            this.Text = "LoupeMediaBox Mask Paint";
            this.KeyDown += new System.Windows.Forms.KeyEventHandler(this.MaskPaintForm_KeyDown);
            this.menuStrip.ResumeLayout(false);
            this.menuStrip.PerformLayout();
            this.statusStrip.ResumeLayout(false);
            this.statusStrip.PerformLayout();
            this.toolPanel.ResumeLayout(false);
            this.toolPanel.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.radiusTrack)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.toleranceTrack)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.opacityTrack)).EndInit();
            this.ResumeLayout(false);
            this.PerformLayout();
        }

        #endregion

        private System.Windows.Forms.MenuStrip menuStrip;
        private System.Windows.Forms.ToolStripMenuItem fileMenu;
        private System.Windows.Forms.ToolStripMenuItem openImageMenuItem;
        private System.Windows.Forms.ToolStripMenuItem loadMaskMenuItem;
        private System.Windows.Forms.ToolStripMenuItem saveMaskMenuItem;
        private System.Windows.Forms.ToolStripMenuItem saveOverlayMenuItem;
        private System.Windows.Forms.ToolStripSeparator fileSeparator;
        private System.Windows.Forms.ToolStripMenuItem quitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem editMenu;
        private System.Windows.Forms.ToolStripMenuItem undoMenuItem;
        private System.Windows.Forms.ToolStripMenuItem redoMenuItem;
        private System.Windows.Forms.ToolStripMenuItem smallerBrushMenuItem;
        private System.Windows.Forms.ToolStripMenuItem largerBrushMenuItem;
        private System.Windows.Forms.ToolStripMenuItem selectMenu;
        private System.Windows.Forms.ToolStripMenuItem viewMenu;
        private System.Windows.Forms.ToolStripMenuItem fitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem originalMenuItem;
        private System.Windows.Forms.ToolStripMenuItem pixelGridMenuItem;
        private System.Windows.Forms.StatusStrip statusStrip;
        private System.Windows.Forms.ToolStripStatusLabel statusLabel;
        public Lmb.WinForms.LoupeMediaBoxControl View;
        private System.Windows.Forms.FlowLayoutPanel toolPanel;
        private System.Windows.Forms.RadioButton handRadio;
        private System.Windows.Forms.RadioButton brushRadio;
        private System.Windows.Forms.RadioButton eraserRadio;
        private System.Windows.Forms.RadioButton fillRadio;
        private System.Windows.Forms.RadioButton selectRectRadio;
        private System.Windows.Forms.RadioButton selectEllipseRadio;
        private System.Windows.Forms.RadioButton selectLassoRadio;
        private System.Windows.Forms.RadioButton selectWandRadio;
        private System.Windows.Forms.Label classesLabel;
        private System.Windows.Forms.ListBox classList;
        private System.Windows.Forms.Label radiusLabel;
        private System.Windows.Forms.TrackBar radiusTrack;
        private System.Windows.Forms.Label toleranceLabel;
        private System.Windows.Forms.TrackBar toleranceTrack;
        private System.Windows.Forms.Label opacityLabel;
        private System.Windows.Forms.TrackBar opacityTrack;
        private System.Windows.Forms.CheckBox showMaskCheck;
    }
}
