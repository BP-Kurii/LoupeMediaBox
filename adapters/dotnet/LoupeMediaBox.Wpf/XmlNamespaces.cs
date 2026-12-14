// One XAML namespace for the control and the core's types it takes in XAML (LayerDefinition,
// the layer style definitions, the enums):
//   xmlns:lmb="https://github.com/BP-Kurii/LoupeMediaBox"
// (clr-namespace:Lmb.Wpf;assembly=LoupeMediaBox.Wpf works as well.)

using System.Windows.Markup;

[assembly: XmlnsDefinition("https://github.com/BP-Kurii/LoupeMediaBox", "Lmb.Wpf")]
[assembly: XmlnsDefinition("https://github.com/BP-Kurii/LoupeMediaBox", "Lmb", AssemblyName = "LoupeMediaBox.Core")]
[assembly: XmlnsPrefix("https://github.com/BP-Kurii/LoupeMediaBox", "lmb")]
