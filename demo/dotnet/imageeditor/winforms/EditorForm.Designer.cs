#nullable disable

namespace Lmb.Demo.ImageEditor
{
    partial class EditorForm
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
            this.View = new Lmb.WinForms.LoupeMediaBoxControl();
            this.toolPanel = new System.Windows.Forms.FlowLayoutPanel();
            this.handRadio = new System.Windows.Forms.RadioButton();
            this.moveRadio = new System.Windows.Forms.RadioButton();
            this.brushRadio = new System.Windows.Forms.RadioButton();
            this.eraserRadio = new System.Windows.Forms.RadioButton();
            this.maskHideRadio = new System.Windows.Forms.RadioButton();
            this.maskRevealRadio = new System.Windows.Forms.RadioButton();
            this.selectRectRadio = new System.Windows.Forms.RadioButton();
            this.selectEllipseRadio = new System.Windows.Forms.RadioButton();
            this.selectLassoRadio = new System.Windows.Forms.RadioButton();
            this.selectWandRadio = new System.Windows.Forms.RadioButton();
            this.textRadio = new System.Windows.Forms.RadioButton();
            this.colorButton = new System.Windows.Forms.Button();
            this.sizeLabel = new System.Windows.Forms.Label();
            this.sizeTrack = new System.Windows.Forms.TrackBar();
            this.strengthLabel = new System.Windows.Forms.Label();
            this.strengthTrack = new System.Windows.Forms.TrackBar();
            this.layersPanel = new System.Windows.Forms.Panel();
            this.layerList = new System.Windows.Forms.ListBox();
            this.layerButtons = new System.Windows.Forms.FlowLayoutPanel();
            this.addLayerButton = new System.Windows.Forms.Button();
            this.addGroupButton = new System.Windows.Forms.Button();
            this.openLayerButton = new System.Windows.Forms.Button();
            this.upButton = new System.Windows.Forms.Button();
            this.downButton = new System.Windows.Forms.Button();
            this.intoGroupButton = new System.Windows.Forms.Button();
            this.outOfGroupButton = new System.Windows.Forms.Button();
            this.removeLayerButton = new System.Windows.Forms.Button();
            this.visibleButton = new System.Windows.Forms.Button();
            this.props = new System.Windows.Forms.TableLayoutPanel();
            this.nameLabel = new System.Windows.Forms.Label();
            this.nameBox = new System.Windows.Forms.TextBox();
            this.opacityLabel = new System.Windows.Forms.Label();
            this.opacityTrack = new System.Windows.Forms.TrackBar();
            this.blendLabel = new System.Windows.Forms.Label();
            this.blendCombo = new System.Windows.Forms.ComboBox();
            this.scopeLabel = new System.Windows.Forms.Label();
            this.scopeCombo = new System.Windows.Forms.ComboBox();
            this.maskLabel = new System.Windows.Forms.Label();
            this.maskRow = new System.Windows.Forms.FlowLayoutPanel();
            this.addMaskButton = new System.Windows.Forms.Button();
            this.removeMaskButton = new System.Windows.Forms.Button();
            this.maskOnCheck = new System.Windows.Forms.CheckBox();
            this.maskInvertedCheck = new System.Windows.Forms.CheckBox();
            this.positionLabel = new System.Windows.Forms.Label();
            this.positionRow = new System.Windows.Forms.FlowLayoutPanel();
            this.xEdit = new System.Windows.Forms.NumericUpDown();
            this.yEdit = new System.Windows.Forms.NumericUpDown();
            this.scaleLabel = new System.Windows.Forms.Label();
            this.scaleEdit = new System.Windows.Forms.NumericUpDown();
            this.angleLabel = new System.Windows.Forms.Label();
            this.angleEdit = new System.Windows.Forms.NumericUpDown();
            this.flipRow = new System.Windows.Forms.FlowLayoutPanel();
            this.flipHCheck = new System.Windows.Forms.CheckBox();
            this.flipVCheck = new System.Windows.Forms.CheckBox();
            this.actionRow = new System.Windows.Forms.FlowLayoutPanel();
            this.resetTransformButton = new System.Windows.Forms.Button();
            this.effectsButton = new System.Windows.Forms.Button();
            this.layerStyleButton = new System.Windows.Forms.Button();
            this.statusStrip = new System.Windows.Forms.StatusStrip();
            this.statusLabel = new System.Windows.Forms.ToolStripStatusLabel();
            this.menuStrip = new System.Windows.Forms.MenuStrip();
            this.fileMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.newMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.openImageMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.openLmbMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.saveLmbMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.fileSeparator1 = new System.Windows.Forms.ToolStripSeparator();
            this.importMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.exportMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.exportLayerMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.fileSeparator2 = new System.Windows.Forms.ToolStripSeparator();
            this.quitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.editMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.undoMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.selectMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.textMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.documentMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.growMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.turnRightMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.turnLeftMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.automaticSizeMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.viewMenu = new System.Windows.Forms.ToolStripMenuItem();
            this.fitMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.originalMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.pixelGridMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.minimapMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.nearestMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.togglePanelsMenuItem = new System.Windows.Forms.ToolStripMenuItem();
            this.toolPanel.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.sizeTrack)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.strengthTrack)).BeginInit();
            this.layersPanel.SuspendLayout();
            this.layerButtons.SuspendLayout();
            this.props.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.opacityTrack)).BeginInit();
            this.maskRow.SuspendLayout();
            this.positionRow.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.xEdit)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.yEdit)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.scaleEdit)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.angleEdit)).BeginInit();
            this.flipRow.SuspendLayout();
            this.actionRow.SuspendLayout();
            this.statusStrip.SuspendLayout();
            this.menuStrip.SuspendLayout();
            this.SuspendLayout();
            //
            // View
            //
            this.View.Dock = System.Windows.Forms.DockStyle.Fill;
            this.View.Name = "View";
            this.View.PixelGrid = true;
            //
            // toolPanel
            //
            this.toolPanel.Controls.Add(this.handRadio);
            this.toolPanel.Controls.Add(this.moveRadio);
            this.toolPanel.Controls.Add(this.brushRadio);
            this.toolPanel.Controls.Add(this.eraserRadio);
            this.toolPanel.Controls.Add(this.maskHideRadio);
            this.toolPanel.Controls.Add(this.maskRevealRadio);
            this.toolPanel.Controls.Add(this.selectRectRadio);
            this.toolPanel.Controls.Add(this.selectEllipseRadio);
            this.toolPanel.Controls.Add(this.selectLassoRadio);
            this.toolPanel.Controls.Add(this.selectWandRadio);
            this.toolPanel.Controls.Add(this.textRadio);
            this.toolPanel.Controls.Add(this.colorButton);
            this.toolPanel.Controls.Add(this.sizeLabel);
            this.toolPanel.Controls.Add(this.sizeTrack);
            this.toolPanel.Controls.Add(this.strengthLabel);
            this.toolPanel.Controls.Add(this.strengthTrack);
            this.toolPanel.BackColor = System.Drawing.SystemColors.Control;
            this.toolPanel.Dock = System.Windows.Forms.DockStyle.Left;
            this.toolPanel.FlowDirection = System.Windows.Forms.FlowDirection.TopDown;
            this.toolPanel.Name = "toolPanel";
            this.toolPanel.Padding = new System.Windows.Forms.Padding(6);
            this.toolPanel.Size = new System.Drawing.Size(150, 600);
            this.toolPanel.WrapContents = false;
            //
            // handRadio
            //
            this.handRadio.AutoSize = true;
            this.handRadio.Name = "handRadio";
            this.handRadio.Text = "Hand (pan)";
            this.handRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // moveRadio
            //
            this.moveRadio.AutoSize = true;
            this.moveRadio.Name = "moveRadio";
            this.moveRadio.Text = "Move layer";
            this.moveRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // brushRadio
            //
            this.brushRadio.AutoSize = true;
            this.brushRadio.Name = "brushRadio";
            this.brushRadio.Text = "Brush";
            this.brushRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // eraserRadio
            //
            this.eraserRadio.AutoSize = true;
            this.eraserRadio.Name = "eraserRadio";
            this.eraserRadio.Text = "Eraser";
            this.eraserRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // maskHideRadio
            //
            this.maskHideRadio.AutoSize = true;
            this.maskHideRadio.Name = "maskHideRadio";
            this.maskHideRadio.Text = "Mask: hide";
            this.maskHideRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // maskRevealRadio
            //
            this.maskRevealRadio.AutoSize = true;
            this.maskRevealRadio.Name = "maskRevealRadio";
            this.maskRevealRadio.Text = "Mask: reveal";
            this.maskRevealRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // selectRectRadio
            //
            this.selectRectRadio.AutoSize = true;
            this.selectRectRadio.Name = "selectRectRadio";
            this.selectRectRadio.Text = "Select: rectangle";
            this.selectRectRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // selectEllipseRadio
            //
            this.selectEllipseRadio.AutoSize = true;
            this.selectEllipseRadio.Name = "selectEllipseRadio";
            this.selectEllipseRadio.Text = "Select: ellipse";
            this.selectEllipseRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // selectLassoRadio
            //
            this.selectLassoRadio.AutoSize = true;
            this.selectLassoRadio.Name = "selectLassoRadio";
            this.selectLassoRadio.Text = "Select: lasso";
            this.selectLassoRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // selectWandRadio
            //
            this.selectWandRadio.AutoSize = true;
            this.selectWandRadio.Name = "selectWandRadio";
            this.selectWandRadio.Text = "Select: magic wand";
            this.selectWandRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // textRadio
            //
            this.textRadio.AutoSize = true;
            this.textRadio.Name = "textRadio";
            this.textRadio.Text = "Text";
            this.textRadio.CheckedChanged += new System.EventHandler(this.ToolRadio_CheckedChanged);
            //
            // colorButton
            //
            this.colorButton.AutoSize = true;
            this.colorButton.Name = "colorButton";
            this.colorButton.Text = "Color…";
            this.colorButton.Click += new System.EventHandler(this.Color_Click);
            //
            // sizeLabel
            //
            this.sizeLabel.AutoSize = true;
            this.sizeLabel.Name = "sizeLabel";
            this.sizeLabel.Text = "Size";
            //
            // sizeTrack
            //
            this.sizeTrack.Maximum = 200;
            this.sizeTrack.Minimum = 0;
            this.sizeTrack.Name = "sizeTrack";
            this.sizeTrack.Size = new System.Drawing.Size(130, 45);
            this.sizeTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.sizeTrack.Value = 8;
            this.sizeTrack.Scroll += new System.EventHandler(this.Size_Scroll);
            //
            // strengthLabel
            //
            this.strengthLabel.AutoSize = true;
            this.strengthLabel.Name = "strengthLabel";
            this.strengthLabel.Text = "Strength";
            //
            // strengthTrack
            //
            this.strengthTrack.Maximum = 100;
            this.strengthTrack.Minimum = 1;
            this.strengthTrack.Name = "strengthTrack";
            this.strengthTrack.Size = new System.Drawing.Size(130, 45);
            this.strengthTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.strengthTrack.Value = 100;
            this.strengthTrack.Scroll += new System.EventHandler(this.Strength_Scroll);
            //
            // layersPanel
            //
            this.layersPanel.Controls.Add(this.layerList);
            this.layersPanel.Controls.Add(this.layerButtons);
            this.layersPanel.Controls.Add(this.props);
            this.layersPanel.BackColor = System.Drawing.SystemColors.Control;
            this.layersPanel.Dock = System.Windows.Forms.DockStyle.Right;
            this.layersPanel.Name = "layersPanel";
            this.layersPanel.Padding = new System.Windows.Forms.Padding(6);
            this.layersPanel.Size = new System.Drawing.Size(340, 600);
            //
            // layerList
            //
            this.layerList.Dock = System.Windows.Forms.DockStyle.Fill;
            this.layerList.IntegralHeight = false;
            this.layerList.Name = "layerList";
            this.layerList.SelectedIndexChanged += new System.EventHandler(this.LayerList_SelectedIndexChanged);
            //
            // layerButtons
            //
            this.layerButtons.Controls.Add(this.addLayerButton);
            this.layerButtons.Controls.Add(this.addGroupButton);
            this.layerButtons.Controls.Add(this.openLayerButton);
            this.layerButtons.Controls.Add(this.upButton);
            this.layerButtons.Controls.Add(this.downButton);
            this.layerButtons.Controls.Add(this.intoGroupButton);
            this.layerButtons.Controls.Add(this.outOfGroupButton);
            this.layerButtons.Controls.Add(this.removeLayerButton);
            this.layerButtons.Controls.Add(this.visibleButton);
            this.layerButtons.AutoSize = true;
            this.layerButtons.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.layerButtons.Name = "layerButtons";
            //
            // addLayerButton
            //
            this.addLayerButton.AutoSize = true;
            this.addLayerButton.Margin = new System.Windows.Forms.Padding(1);
            this.addLayerButton.Name = "addLayerButton";
            this.addLayerButton.Text = "+";
            this.addLayerButton.Click += new System.EventHandler(this.AddLayer_Click);
            //
            // addGroupButton
            //
            this.addGroupButton.AutoSize = true;
            this.addGroupButton.Margin = new System.Windows.Forms.Padding(1);
            this.addGroupButton.Name = "addGroupButton";
            this.addGroupButton.Text = "G";
            this.addGroupButton.Click += new System.EventHandler(this.AddGroup_Click);
            //
            // openLayerButton
            //
            this.openLayerButton.AutoSize = true;
            this.openLayerButton.Margin = new System.Windows.Forms.Padding(1);
            this.openLayerButton.Name = "openLayerButton";
            this.openLayerButton.Text = "Open";
            this.openLayerButton.Click += new System.EventHandler(this.OpenLayer_Click);
            //
            // upButton
            //
            this.upButton.AutoSize = true;
            this.upButton.Margin = new System.Windows.Forms.Padding(1);
            this.upButton.Name = "upButton";
            this.upButton.Text = "↑";
            this.upButton.Click += new System.EventHandler(this.Up_Click);
            //
            // downButton
            //
            this.downButton.AutoSize = true;
            this.downButton.Margin = new System.Windows.Forms.Padding(1);
            this.downButton.Name = "downButton";
            this.downButton.Text = "↓";
            this.downButton.Click += new System.EventHandler(this.Down_Click);
            //
            // intoGroupButton
            //
            this.intoGroupButton.AutoSize = true;
            this.intoGroupButton.Margin = new System.Windows.Forms.Padding(1);
            this.intoGroupButton.Name = "intoGroupButton";
            this.intoGroupButton.Text = "→G";
            this.intoGroupButton.Click += new System.EventHandler(this.IntoGroup_Click);
            //
            // outOfGroupButton
            //
            this.outOfGroupButton.AutoSize = true;
            this.outOfGroupButton.Margin = new System.Windows.Forms.Padding(1);
            this.outOfGroupButton.Name = "outOfGroupButton";
            this.outOfGroupButton.Text = "G←";
            this.outOfGroupButton.Click += new System.EventHandler(this.OutOfGroup_Click);
            //
            // removeLayerButton
            //
            this.removeLayerButton.AutoSize = true;
            this.removeLayerButton.Margin = new System.Windows.Forms.Padding(1);
            this.removeLayerButton.Name = "removeLayerButton";
            this.removeLayerButton.Text = "✕";
            this.removeLayerButton.Click += new System.EventHandler(this.RemoveLayer_Click);
            //
            // visibleButton
            //
            this.visibleButton.AutoSize = true;
            this.visibleButton.Margin = new System.Windows.Forms.Padding(1);
            this.visibleButton.Name = "visibleButton";
            this.visibleButton.Text = "Visible";
            this.visibleButton.Click += new System.EventHandler(this.Visible_Click);
            //
            // props
            //
            this.props.ColumnStyles.Add(new System.Windows.Forms.ColumnStyle(System.Windows.Forms.SizeType.Absolute, 70F));
            this.props.ColumnStyles.Add(new System.Windows.Forms.ColumnStyle());
            this.props.Controls.Add(this.nameLabel, 0, 0);
            this.props.Controls.Add(this.nameBox, 1, 0);
            this.props.Controls.Add(this.opacityLabel, 0, 1);
            this.props.Controls.Add(this.opacityTrack, 1, 1);
            this.props.Controls.Add(this.blendLabel, 0, 2);
            this.props.Controls.Add(this.blendCombo, 1, 2);
            this.props.Controls.Add(this.scopeLabel, 0, 3);
            this.props.Controls.Add(this.scopeCombo, 1, 3);
            this.props.Controls.Add(this.maskLabel, 0, 4);
            this.props.Controls.Add(this.maskRow, 1, 4);
            this.props.Controls.Add(this.positionLabel, 0, 5);
            this.props.Controls.Add(this.positionRow, 1, 5);
            this.props.Controls.Add(this.scaleLabel, 0, 6);
            this.props.Controls.Add(this.scaleEdit, 1, 6);
            this.props.Controls.Add(this.angleLabel, 0, 7);
            this.props.Controls.Add(this.angleEdit, 1, 7);
            this.props.Controls.Add(this.flipRow, 1, 8);
            this.props.Controls.Add(this.actionRow, 1, 9);
            this.props.AutoSize = true;
            this.props.ColumnCount = 2;
            this.props.Dock = System.Windows.Forms.DockStyle.Bottom;
            this.props.Name = "props";
            this.props.RowCount = 10;
            //
            // nameLabel
            //
            this.nameLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.nameLabel.AutoSize = true;
            this.nameLabel.Name = "nameLabel";
            this.nameLabel.Text = "Name";
            //
            // nameBox
            //
            this.nameBox.Name = "nameBox";
            this.nameBox.Size = new System.Drawing.Size(220, 23);
            this.nameBox.Leave += new System.EventHandler(this.NameBox_Leave);
            //
            // opacityLabel
            //
            this.opacityLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.opacityLabel.AutoSize = true;
            this.opacityLabel.Name = "opacityLabel";
            this.opacityLabel.Text = "Opacity";
            //
            // opacityTrack
            //
            this.opacityTrack.Maximum = 100;
            this.opacityTrack.Minimum = 0;
            this.opacityTrack.Name = "opacityTrack";
            this.opacityTrack.Size = new System.Drawing.Size(220, 45);
            this.opacityTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.opacityTrack.Value = 100;
            this.opacityTrack.Scroll += new System.EventHandler(this.Opacity_Scroll);
            //
            // blendLabel
            //
            this.blendLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.blendLabel.AutoSize = true;
            this.blendLabel.Name = "blendLabel";
            this.blendLabel.Text = "Blend";
            //
            // blendCombo
            //
            this.blendCombo.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.blendCombo.Name = "blendCombo";
            this.blendCombo.Size = new System.Drawing.Size(220, 23);
            this.blendCombo.SelectedIndexChanged += new System.EventHandler(this.Blend_SelectedIndexChanged);
            //
            // scopeLabel
            //
            this.scopeLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.scopeLabel.AutoSize = true;
            this.scopeLabel.Name = "scopeLabel";
            this.scopeLabel.Text = "Scope";
            //
            // scopeCombo
            //
            this.scopeCombo.Items.AddRange(new object[] {
            "Global",
            "Within group",
            "Layer below only"});
            this.scopeCombo.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.scopeCombo.Name = "scopeCombo";
            this.scopeCombo.Size = new System.Drawing.Size(220, 23);
            this.scopeCombo.SelectedIndexChanged += new System.EventHandler(this.Scope_SelectedIndexChanged);
            //
            // maskLabel
            //
            this.maskLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.maskLabel.AutoSize = true;
            this.maskLabel.Name = "maskLabel";
            this.maskLabel.Text = "Mask";
            //
            // maskRow
            //
            this.maskRow.Controls.Add(this.addMaskButton);
            this.maskRow.Controls.Add(this.removeMaskButton);
            this.maskRow.Controls.Add(this.maskOnCheck);
            this.maskRow.Controls.Add(this.maskInvertedCheck);
            this.maskRow.AutoSize = true;
            this.maskRow.Margin = new System.Windows.Forms.Padding(0);
            this.maskRow.Name = "maskRow";
            this.maskRow.WrapContents = false;
            //
            // addMaskButton
            //
            this.addMaskButton.AutoSize = true;
            this.addMaskButton.Margin = new System.Windows.Forms.Padding(1);
            this.addMaskButton.Name = "addMaskButton";
            this.addMaskButton.Text = "Add mask";
            this.addMaskButton.Click += new System.EventHandler(this.AddMask_Click);
            //
            // removeMaskButton
            //
            this.removeMaskButton.AutoSize = true;
            this.removeMaskButton.Margin = new System.Windows.Forms.Padding(1);
            this.removeMaskButton.Name = "removeMaskButton";
            this.removeMaskButton.Text = "Remove";
            this.removeMaskButton.Click += new System.EventHandler(this.RemoveMask_Click);
            //
            // maskOnCheck
            //
            this.maskOnCheck.AutoSize = true;
            this.maskOnCheck.Name = "maskOnCheck";
            this.maskOnCheck.Text = "on";
            this.maskOnCheck.CheckedChanged += new System.EventHandler(this.MaskOn_CheckedChanged);
            //
            // maskInvertedCheck
            //
            this.maskInvertedCheck.AutoSize = true;
            this.maskInvertedCheck.Name = "maskInvertedCheck";
            this.maskInvertedCheck.Text = "inverted";
            this.maskInvertedCheck.CheckedChanged += new System.EventHandler(this.MaskInverted_CheckedChanged);
            //
            // positionLabel
            //
            this.positionLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.positionLabel.AutoSize = true;
            this.positionLabel.Name = "positionLabel";
            this.positionLabel.Text = "Position";
            //
            // positionRow
            //
            this.positionRow.Controls.Add(this.xEdit);
            this.positionRow.Controls.Add(this.yEdit);
            this.positionRow.AutoSize = true;
            this.positionRow.Margin = new System.Windows.Forms.Padding(0);
            this.positionRow.Name = "positionRow";
            this.positionRow.WrapContents = false;
            //
            // xEdit
            //
            this.xEdit.DecimalPlaces = 1;
            this.xEdit.Increment = new decimal(new int[] { 1, 0, 0, 0 });
            this.xEdit.Maximum = new decimal(new int[] { 100000, 0, 0, 0 });
            this.xEdit.Minimum = new decimal(new int[] { 100000, 0, 0, -2147483648 });
            this.xEdit.Name = "xEdit";
            this.xEdit.Size = new System.Drawing.Size(80, 23);
            this.xEdit.ValueChanged += new System.EventHandler(this.Transform_Changed);
            //
            // yEdit
            //
            this.yEdit.DecimalPlaces = 1;
            this.yEdit.Increment = new decimal(new int[] { 1, 0, 0, 0 });
            this.yEdit.Maximum = new decimal(new int[] { 100000, 0, 0, 0 });
            this.yEdit.Minimum = new decimal(new int[] { 100000, 0, 0, -2147483648 });
            this.yEdit.Name = "yEdit";
            this.yEdit.Size = new System.Drawing.Size(80, 23);
            this.yEdit.ValueChanged += new System.EventHandler(this.Transform_Changed);
            //
            // scaleLabel
            //
            this.scaleLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.scaleLabel.AutoSize = true;
            this.scaleLabel.Name = "scaleLabel";
            this.scaleLabel.Text = "Scale %";
            //
            // scaleEdit
            //
            this.scaleEdit.DecimalPlaces = 1;
            this.scaleEdit.Increment = new decimal(new int[] { 5, 0, 0, 0 });
            this.scaleEdit.Maximum = new decimal(new int[] { 10000, 0, 0, 0 });
            this.scaleEdit.Minimum = new decimal(new int[] { 1, 0, 0, 0 });
            this.scaleEdit.Name = "scaleEdit";
            this.scaleEdit.Size = new System.Drawing.Size(80, 23);
            this.scaleEdit.ValueChanged += new System.EventHandler(this.Transform_Changed);
            //
            // angleLabel
            //
            this.angleLabel.Anchor = System.Windows.Forms.AnchorStyles.Left;
            this.angleLabel.AutoSize = true;
            this.angleLabel.Name = "angleLabel";
            this.angleLabel.Text = "Angle °";
            //
            // angleEdit
            //
            this.angleEdit.DecimalPlaces = 1;
            this.angleEdit.Increment = new decimal(new int[] { 5, 0, 0, 0 });
            this.angleEdit.Maximum = new decimal(new int[] { 180, 0, 0, 0 });
            this.angleEdit.Minimum = new decimal(new int[] { 180, 0, 0, -2147483648 });
            this.angleEdit.Name = "angleEdit";
            this.angleEdit.Size = new System.Drawing.Size(80, 23);
            this.angleEdit.ValueChanged += new System.EventHandler(this.Transform_Changed);
            //
            // flipRow
            //
            this.flipRow.Controls.Add(this.flipHCheck);
            this.flipRow.Controls.Add(this.flipVCheck);
            this.flipRow.AutoSize = true;
            this.flipRow.Margin = new System.Windows.Forms.Padding(0);
            this.flipRow.Name = "flipRow";
            this.flipRow.WrapContents = false;
            //
            // flipHCheck
            //
            this.flipHCheck.AutoSize = true;
            this.flipHCheck.Name = "flipHCheck";
            this.flipHCheck.Text = "mirror ↔";
            this.flipHCheck.CheckedChanged += new System.EventHandler(this.Transform_Changed);
            //
            // flipVCheck
            //
            this.flipVCheck.AutoSize = true;
            this.flipVCheck.Name = "flipVCheck";
            this.flipVCheck.Text = "mirror ↕";
            this.flipVCheck.CheckedChanged += new System.EventHandler(this.Transform_Changed);
            //
            // actionRow
            //
            this.actionRow.Controls.Add(this.resetTransformButton);
            this.actionRow.Controls.Add(this.effectsButton);
            this.actionRow.Controls.Add(this.layerStyleButton);
            this.actionRow.AutoSize = true;
            this.actionRow.Margin = new System.Windows.Forms.Padding(0);
            this.actionRow.Name = "actionRow";
            this.actionRow.WrapContents = false;
            //
            // resetTransformButton
            //
            this.resetTransformButton.AutoSize = true;
            this.resetTransformButton.Margin = new System.Windows.Forms.Padding(1);
            this.resetTransformButton.Name = "resetTransformButton";
            this.resetTransformButton.Text = "Reset transform";
            this.resetTransformButton.Click += new System.EventHandler(this.ResetTransform_Click);
            //
            // effectsButton
            //
            this.effectsButton.AutoSize = true;
            this.effectsButton.Margin = new System.Windows.Forms.Padding(1);
            this.effectsButton.Name = "effectsButton";
            this.effectsButton.Text = "Effects…";
            this.effectsButton.Click += new System.EventHandler(this.Effects_Click);
            //
            // layerStyleButton
            //
            this.layerStyleButton.AutoSize = true;
            this.layerStyleButton.Margin = new System.Windows.Forms.Padding(1);
            this.layerStyleButton.Name = "layerStyleButton";
            this.layerStyleButton.Text = "Layer Style…";
            this.layerStyleButton.Click += new System.EventHandler(this.LayerStyle_Click);
            //
            // statusStrip
            //
            this.statusStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.statusLabel});
            this.statusStrip.Name = "statusStrip";
            //
            // statusLabel
            //
            this.statusLabel.Name = "statusLabel";
            //
            // menuStrip
            //
            this.menuStrip.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.fileMenu,
            this.editMenu,
            this.selectMenu,
            this.textMenu,
            this.documentMenu,
            this.viewMenu});
            this.menuStrip.Location = new System.Drawing.Point(0, 0);
            this.menuStrip.Name = "menuStrip";
            this.menuStrip.Size = new System.Drawing.Size(1284, 24);
            //
            // fileMenu
            //
            this.fileMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.newMenuItem,
            this.openImageMenuItem,
            this.openLmbMenuItem,
            this.saveLmbMenuItem,
            this.fileSeparator1,
            this.importMenuItem,
            this.exportMenuItem,
            this.exportLayerMenuItem,
            this.fileSeparator2,
            this.quitMenuItem});
            this.fileMenu.Name = "fileMenu";
            this.fileMenu.Text = "&File";
            //
            // newMenuItem
            //
            this.newMenuItem.Name = "newMenuItem";
            this.newMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.N)));
            this.newMenuItem.Text = "&New (1920 x 1080)";
            this.newMenuItem.Click += new System.EventHandler(this.New_Click);
            //
            // openImageMenuItem
            //
            this.openImageMenuItem.Name = "openImageMenuItem";
            this.openImageMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.O)));
            this.openImageMenuItem.Text = "&Open image…";
            this.openImageMenuItem.Click += new System.EventHandler(this.OpenImage_Click);
            //
            // openLmbMenuItem
            //
            this.openLmbMenuItem.Name = "openLmbMenuItem";
            this.openLmbMenuItem.Text = "Open .&lmb…";
            this.openLmbMenuItem.Click += new System.EventHandler(this.OpenLmb_Click);
            //
            // saveLmbMenuItem
            //
            this.saveLmbMenuItem.Name = "saveLmbMenuItem";
            this.saveLmbMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.S)));
            this.saveLmbMenuItem.Text = "&Save .lmb…";
            this.saveLmbMenuItem.Click += new System.EventHandler(this.SaveLmb_Click);
            //
            // fileSeparator1
            //
            this.fileSeparator1.Name = "fileSeparator1";
            //
            // importMenuItem
            //
            this.importMenuItem.Name = "importMenuItem";
            this.importMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.I)));
            this.importMenuItem.Text = "Import as layer…";
            this.importMenuItem.Click += new System.EventHandler(this.OpenLayer_Click);
            //
            // exportMenuItem
            //
            this.exportMenuItem.Name = "exportMenuItem";
            this.exportMenuItem.ShortcutKeys = ((System.Windows.Forms.Keys)((System.Windows.Forms.Keys.Control | System.Windows.Forms.Keys.E)));
            this.exportMenuItem.Text = "&Export picture…";
            this.exportMenuItem.Click += new System.EventHandler(this.Export_Click);
            //
            // exportLayerMenuItem
            //
            this.exportLayerMenuItem.Name = "exportLayerMenuItem";
            this.exportLayerMenuItem.Text = "Export &layer…";
            this.exportLayerMenuItem.Click += new System.EventHandler(this.ExportLayer_Click);
            //
            // fileSeparator2
            //
            this.fileSeparator2.Name = "fileSeparator2";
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
            this.undoMenuItem});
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
            // selectMenu
            //
            this.selectMenu.Name = "selectMenu";
            this.selectMenu.Text = "&Select";
            //
            // textMenu
            //
            this.textMenu.Name = "textMenu";
            this.textMenu.Text = "&Text";
            //
            // documentMenu
            //
            this.documentMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.growMenuItem,
            this.turnRightMenuItem,
            this.turnLeftMenuItem,
            this.automaticSizeMenuItem});
            this.documentMenu.Name = "documentMenu";
            this.documentMenu.Text = "&Document";
            //
            // growMenuItem
            //
            this.growMenuItem.Name = "growMenuItem";
            this.growMenuItem.Text = "Grow by 100 px";
            this.growMenuItem.Click += new System.EventHandler(this.Grow_Click);
            //
            // turnRightMenuItem
            //
            this.turnRightMenuItem.Name = "turnRightMenuItem";
            this.turnRightMenuItem.Text = "Turn 90° clockwise";
            this.turnRightMenuItem.Click += new System.EventHandler(this.TurnRight_Click);
            //
            // turnLeftMenuItem
            //
            this.turnLeftMenuItem.Name = "turnLeftMenuItem";
            this.turnLeftMenuItem.Text = "Turn 90° counter-clockwise";
            this.turnLeftMenuItem.Click += new System.EventHandler(this.TurnLeft_Click);
            //
            // automaticSizeMenuItem
            //
            this.automaticSizeMenuItem.Name = "automaticSizeMenuItem";
            this.automaticSizeMenuItem.Text = "Automatic size";
            this.automaticSizeMenuItem.Click += new System.EventHandler(this.AutomaticSize_Click);
            //
            // viewMenu
            //
            this.viewMenu.DropDownItems.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.fitMenuItem,
            this.originalMenuItem,
            this.pixelGridMenuItem,
            this.minimapMenuItem,
            this.nearestMenuItem,
            this.togglePanelsMenuItem});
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
            this.pixelGridMenuItem.CheckOnClick = true;
            this.pixelGridMenuItem.CheckState = System.Windows.Forms.CheckState.Checked;
            this.pixelGridMenuItem.Checked = true;
            this.pixelGridMenuItem.Name = "pixelGridMenuItem";
            this.pixelGridMenuItem.Text = "Pixel grid (from 800 %)";
            this.pixelGridMenuItem.CheckedChanged += new System.EventHandler(this.PixelGrid_CheckedChanged);
            //
            // minimapMenuItem
            //
            this.minimapMenuItem.CheckOnClick = true;
            this.minimapMenuItem.Name = "minimapMenuItem";
            this.minimapMenuItem.Text = "Minimap";
            this.minimapMenuItem.CheckedChanged += new System.EventHandler(this.Minimap_CheckedChanged);
            //
            // nearestMenuItem
            //
            this.nearestMenuItem.CheckOnClick = true;
            this.nearestMenuItem.Name = "nearestMenuItem";
            this.nearestMenuItem.Text = "Pixel-exact zoom (nearest)";
            this.nearestMenuItem.CheckedChanged += new System.EventHandler(this.Nearest_CheckedChanged);
            //
            // togglePanelsMenuItem
            //
            this.togglePanelsMenuItem.Name = "togglePanelsMenuItem";
            this.togglePanelsMenuItem.Text = "Hide / show the panels (Tab)";
            this.togglePanelsMenuItem.Click += new System.EventHandler(this.TogglePanels_Click);
            //
            // EditorForm
            //
            this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
            this.ClientSize = new System.Drawing.Size(1284, 781);
            this.MainMenuStrip = this.menuStrip;
            this.Name = "EditorForm";
            this.Text = "LoupeMediaBox Image Editor";
            this.Controls.Add(this.View);
            this.Controls.Add(this.toolPanel);
            this.Controls.Add(this.layersPanel);
            this.Controls.Add(this.statusStrip);
            this.Controls.Add(this.menuStrip);
            this.menuStrip.ResumeLayout(false);
            this.menuStrip.PerformLayout();
            this.statusStrip.ResumeLayout(false);
            this.statusStrip.PerformLayout();
            this.actionRow.ResumeLayout(false);
            this.actionRow.PerformLayout();
            this.flipRow.ResumeLayout(false);
            this.flipRow.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.angleEdit)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.scaleEdit)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.yEdit)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.xEdit)).EndInit();
            this.positionRow.ResumeLayout(false);
            this.positionRow.PerformLayout();
            this.maskRow.ResumeLayout(false);
            this.maskRow.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.opacityTrack)).EndInit();
            this.props.ResumeLayout(false);
            this.props.PerformLayout();
            this.layerButtons.ResumeLayout(false);
            this.layerButtons.PerformLayout();
            this.layersPanel.ResumeLayout(false);
            this.layersPanel.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.strengthTrack)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.sizeTrack)).EndInit();
            this.toolPanel.ResumeLayout(false);
            this.toolPanel.PerformLayout();
            this.ResumeLayout(false);
            this.PerformLayout();
        }

        #endregion

        public Lmb.WinForms.LoupeMediaBoxControl View;
        private System.Windows.Forms.FlowLayoutPanel toolPanel;
        private System.Windows.Forms.RadioButton handRadio;
        private System.Windows.Forms.RadioButton moveRadio;
        private System.Windows.Forms.RadioButton brushRadio;
        private System.Windows.Forms.RadioButton eraserRadio;
        private System.Windows.Forms.RadioButton maskHideRadio;
        private System.Windows.Forms.RadioButton maskRevealRadio;
        private System.Windows.Forms.RadioButton selectRectRadio;
        private System.Windows.Forms.RadioButton selectEllipseRadio;
        private System.Windows.Forms.RadioButton selectLassoRadio;
        private System.Windows.Forms.RadioButton selectWandRadio;
        private System.Windows.Forms.RadioButton textRadio;
        private System.Windows.Forms.Button colorButton;
        private System.Windows.Forms.Label sizeLabel;
        private System.Windows.Forms.TrackBar sizeTrack;
        private System.Windows.Forms.Label strengthLabel;
        private System.Windows.Forms.TrackBar strengthTrack;
        private System.Windows.Forms.Panel layersPanel;
        private System.Windows.Forms.ListBox layerList;
        private System.Windows.Forms.FlowLayoutPanel layerButtons;
        private System.Windows.Forms.Button addLayerButton;
        private System.Windows.Forms.Button addGroupButton;
        private System.Windows.Forms.Button openLayerButton;
        private System.Windows.Forms.Button upButton;
        private System.Windows.Forms.Button downButton;
        private System.Windows.Forms.Button intoGroupButton;
        private System.Windows.Forms.Button outOfGroupButton;
        private System.Windows.Forms.Button removeLayerButton;
        private System.Windows.Forms.Button visibleButton;
        private System.Windows.Forms.TableLayoutPanel props;
        private System.Windows.Forms.Label nameLabel;
        private System.Windows.Forms.TextBox nameBox;
        private System.Windows.Forms.Label opacityLabel;
        private System.Windows.Forms.TrackBar opacityTrack;
        private System.Windows.Forms.Label blendLabel;
        private System.Windows.Forms.ComboBox blendCombo;
        private System.Windows.Forms.Label scopeLabel;
        private System.Windows.Forms.ComboBox scopeCombo;
        private System.Windows.Forms.Label maskLabel;
        private System.Windows.Forms.FlowLayoutPanel maskRow;
        private System.Windows.Forms.Button addMaskButton;
        private System.Windows.Forms.Button removeMaskButton;
        private System.Windows.Forms.CheckBox maskOnCheck;
        private System.Windows.Forms.CheckBox maskInvertedCheck;
        private System.Windows.Forms.Label positionLabel;
        private System.Windows.Forms.FlowLayoutPanel positionRow;
        private System.Windows.Forms.NumericUpDown xEdit;
        private System.Windows.Forms.NumericUpDown yEdit;
        private System.Windows.Forms.Label scaleLabel;
        private System.Windows.Forms.NumericUpDown scaleEdit;
        private System.Windows.Forms.Label angleLabel;
        private System.Windows.Forms.NumericUpDown angleEdit;
        private System.Windows.Forms.FlowLayoutPanel flipRow;
        private System.Windows.Forms.CheckBox flipHCheck;
        private System.Windows.Forms.CheckBox flipVCheck;
        private System.Windows.Forms.FlowLayoutPanel actionRow;
        private System.Windows.Forms.Button resetTransformButton;
        private System.Windows.Forms.Button effectsButton;
        private System.Windows.Forms.Button layerStyleButton;
        private System.Windows.Forms.StatusStrip statusStrip;
        private System.Windows.Forms.ToolStripStatusLabel statusLabel;
        private System.Windows.Forms.MenuStrip menuStrip;
        private System.Windows.Forms.ToolStripMenuItem fileMenu;
        private System.Windows.Forms.ToolStripMenuItem newMenuItem;
        private System.Windows.Forms.ToolStripMenuItem openImageMenuItem;
        private System.Windows.Forms.ToolStripMenuItem openLmbMenuItem;
        private System.Windows.Forms.ToolStripMenuItem saveLmbMenuItem;
        private System.Windows.Forms.ToolStripSeparator fileSeparator1;
        private System.Windows.Forms.ToolStripMenuItem importMenuItem;
        private System.Windows.Forms.ToolStripMenuItem exportMenuItem;
        private System.Windows.Forms.ToolStripMenuItem exportLayerMenuItem;
        private System.Windows.Forms.ToolStripSeparator fileSeparator2;
        private System.Windows.Forms.ToolStripMenuItem quitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem editMenu;
        private System.Windows.Forms.ToolStripMenuItem undoMenuItem;
        private System.Windows.Forms.ToolStripMenuItem selectMenu;
        private System.Windows.Forms.ToolStripMenuItem textMenu;
        private System.Windows.Forms.ToolStripMenuItem documentMenu;
        private System.Windows.Forms.ToolStripMenuItem growMenuItem;
        private System.Windows.Forms.ToolStripMenuItem turnRightMenuItem;
        private System.Windows.Forms.ToolStripMenuItem turnLeftMenuItem;
        private System.Windows.Forms.ToolStripMenuItem automaticSizeMenuItem;
        private System.Windows.Forms.ToolStripMenuItem viewMenu;
        private System.Windows.Forms.ToolStripMenuItem fitMenuItem;
        private System.Windows.Forms.ToolStripMenuItem originalMenuItem;
        private System.Windows.Forms.ToolStripMenuItem pixelGridMenuItem;
        private System.Windows.Forms.ToolStripMenuItem minimapMenuItem;
        private System.Windows.Forms.ToolStripMenuItem nearestMenuItem;
        private System.Windows.Forms.ToolStripMenuItem togglePanelsMenuItem;
    }
}
