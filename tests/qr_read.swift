// qr_read.swift - what macOS reads in pictures of QR codes, each text ended with a 0. For qr_test.py and ui_test.py.
import AppKit
import Vision
for path in CommandLine.arguments.dropFirst() {
  let ask = VNDetectBarcodesRequest()
  ask.symbologies = [.qr]
  if let image = NSImage(contentsOfFile: path)?.cgImage(forProposedRect: nil, context: nil, hints: nil) { try? VNImageRequestHandler(cgImage: image, options: [:]).perform([ask]) }
  print(ask.results?.first?.payloadStringValue ?? "", terminator: "\0")
}
