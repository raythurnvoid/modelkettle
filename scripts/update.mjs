// The signed file that tells an installed program about a release. Upkeep::update in service/upkeep.cpp reads it.
import { createHash, createPublicKey, sign } from 'node:crypto'

// `zip` is the content of the ZIP, `key` a private P-256 key.
export function update_file(version, zip, key) {
  const text = [version, createHash('sha256').update(zip).digest('hex'), zip.length].join(' ')
  return `${text} ${sign('sha256', Buffer.from(text), { key, dsaEncoding: 'ieee-p1363' }).toString('hex')}\n`
}

// The public half of a private key, in the form of service/release.cpp.
export function public_key(key) {
  const { x, y } = createPublicKey(key).export({ format: 'jwk' })
  return Buffer.concat([Buffer.from(x, 'base64url'), Buffer.from(y, 'base64url')]).toString('hex')
}
